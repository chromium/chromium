// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/file_system_access/file_system_access_handle_base.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/barrier_callback.h"
#include "base/base_paths.h"
#include "base/feature_list.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/safe_base_name.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "content/browser/file_system_access/features.h"
#include "content/browser/file_system_access/file_system_access_directory_handle_impl.h"
#include "content/browser/file_system_access/file_system_access_error.h"
#include "content/browser/file_system_access/file_system_access_file_handle_impl.h"
#include "content/browser/file_system_access/file_system_access_manager_impl.h"
#include "content/browser/file_system_access/file_system_access_safe_move_helper.h"
#include "content/browser/file_system_access/file_system_access_transfer_token_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/file_system_access_permission_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_client.h"
#include "mojo/public/cpp/bindings/message.h"
#include "storage/browser/file_system/file_system_features.h"
#include "storage/browser/file_system/file_system_operation.h"
#include "storage/browser/file_system/file_system_operation_runner.h"
#include "storage/browser/file_system/file_system_url.h"
#include "storage/common/file_system/file_system_types.h"
#include "storage/common/file_system/file_system_util.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_error.mojom.h"

namespace content {

using LockHandle = FileSystemAccessLockManager::LockHandle;

namespace {
std::string GetURLDisplayName(const storage::FileSystemURL& url) {
  return base::UTF16ToUTF8(url.path().BaseName().LossyDisplayName());
}

void RunSecurityError(
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback) {
  std::move(callback).Run(file_system_access_error::FromStatus(
      blink::mojom::FileSystemAccessStatus::kSecurityError));
}

using HandleType = FileSystemAccessPermissionContext::HandleType;
using EntryList = std::vector<std::pair<base::FilePath, HandleType>>;

// Returns whether the sensitive entry blocklist matches `url` by its path. It
// never matches external paths, and it matches Android content URIs by their
// provider, which a move does not change.
bool IsMatchedByPath(const storage::FileSystemURL& url) {
  return url.type() == storage::kFileSystemTypeLocal
#if BUILDFLAG(IS_ANDROID)
         && !url.path().IsContentUri()
#endif
      ;
}

// Lists the entries under `dir` as paths relative to it with handle types, or
// returns std::nullopt if any entry cannot be listed, so that none escapes a
// check. Walks one directory at a time instead of using a recursive
// base::FileEnumerator, which silently skips subtrees it cannot inspect, such
// as OneDrive placeholders on Windows. Must run on a blocking thread.
std::optional<EntryList> GetDescendants(const base::FilePath& dir) {
  int file_type =
      base::FileEnumerator::FILES | base::FileEnumerator::DIRECTORIES;
#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
  file_type |= base::FileEnumerator::SHOW_SYM_LINKS;
#endif
  EntryList descendants;
  std::vector<base::FilePath> pending_dirs = {dir};
  while (!pending_dirs.empty()) {
    const base::FilePath current_dir = std::move(pending_dirs.back());
    pending_dirs.pop_back();
    base::FileEnumerator enumerator(
        current_dir, /*recursive=*/false, file_type,
        base::FilePath::StringType(),
        base::FileEnumerator::FolderSearchPolicy::ALL,
        base::FileEnumerator::ErrorPolicy::STOP_ENUMERATION);
    // Read only by the POSIX check below.
    [[maybe_unused]] size_t entry_count = 0;
    for (base::FilePath path = enumerator.Next(); !path.empty();
         path = enumerator.Next()) {
      ++entry_count;
      // List links as files instead of descending into them: a move carries the
      // link, not its target.
      const bool is_directory =
          enumerator.GetInfo().IsDirectory() && !base::IsLink(path);
      base::FilePath relative_path;
      if (!dir.AppendRelativePath(path, &relative_path)) {
        return std::nullopt;
      }
      descendants.emplace_back(
          std::move(relative_path),
          is_directory ? HandleType::kDirectory : HandleType::kFile);
      if (is_directory) {
        pending_dirs.push_back(std::move(path));
      }
    }
    if (enumerator.GetError() != base::File::FILE_OK) {
      return std::nullopt;
    }
#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
    // Even with STOP_ENUMERATION, the enumerator skips entries it cannot
    // lstat(), such as those of a directory that is readable but not
    // searchable. Count the names with readdir() alone, and fail closed if an
    // entry is missing.
    base::FileEnumerator names(
        current_dir, /*recursive=*/false, base::FileEnumerator::NAMES_ONLY,
        base::FilePath::StringType(),
        base::FileEnumerator::FolderSearchPolicy::ALL,
        base::FileEnumerator::ErrorPolicy::STOP_ENUMERATION);
    size_t name_count = 0;
    for (base::FilePath name = names.Next(); !name.empty();
         name = names.Next()) {
      ++name_count;
    }
    if (names.GetError() != base::File::FILE_OK || name_count != entry_count) {
      return std::nullopt;
    }
#endif
  }
  return descendants;
}

// Lists the entries under `source` at the paths they would have under
// `destination`, or returns std::nullopt as GetDescendants() does.
std::optional<EntryList> GetMovedDescendants(
    const base::FilePath& source,
    const base::FilePath& destination) {
  std::optional<EntryList> descendants = GetDescendants(source);
  if (descendants.has_value()) {
    for (auto& [path, handle_type] : *descendants) {
      path = destination.Append(path);
    }
  }
  return descendants;
}

// Checks each of `entries` for writing against the sensitive entry blocklist
// one at a time, then runs `callback` with whether all of them are allowed;
// std::nullopt counts as blocked. Each step is posted to avoid deep recursion
// when the permission context replies synchronously.
// TODO(crbug.com/40198034): Before directory moves ship, check a subtree in one
// batched FileSystemAccessPermissionContext call. That avoids a block rule
// copy, a thread-pool task, and a duration sample per entry, and keeps the
// path-matching policy out of content.
void ConfirmSensitiveEntriesAccess(
    base::WeakPtr<FileSystemAccessHandleBase> handle,
    base::OnceCallback<void(bool)> callback,
    std::optional<EntryList> entries) {
  using SensitiveEntryResult =
      FileSystemAccessPermissionContext::SensitiveEntryResult;

  if (!handle) {
    return;
  }
  auto* permission_context = handle->manager()->permission_context();
  if (!entries.has_value() || !permission_context) {
    std::move(callback).Run(false);
    return;
  }
  if (entries->empty()) {
    std::move(callback).Run(true);
    return;
  }

  auto [path, handle_type] = std::move(entries->back());
  entries->pop_back();
  const auto origin = handle->context().storage_key.origin();
  const auto frame_id = handle->context().frame_id;
  auto on_checked = base::BindOnce(
      [](base::WeakPtr<FileSystemAccessHandleBase> handle,
         base::OnceCallback<void(bool)> callback,
         std::optional<EntryList> entries, SensitiveEntryResult result) {
        if (!handle) {
          return;
        }
        if (result != SensitiveEntryResult::kAllowed) {
          std::move(callback).Run(false);
          return;
        }
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(&ConfirmSensitiveEntriesAccess, std::move(handle),
                           std::move(callback), std::move(entries)));
      },
      std::move(handle), std::move(callback), std::move(entries));
  permission_context->ConfirmSensitiveEntryAccess(
      origin, PathInfo(std::move(path)), handle_type,
      FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite,
      frame_id,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          std::move(on_checked), SensitiveEntryResult::kAbort));
}

}  // namespace

FileSystemAccessHandleBase::FileSystemAccessHandleBase(
    FileSystemAccessManagerImpl* manager,
    const BindingContext& context,
    const storage::FileSystemURL& url,
    const SharedHandleState& handle_state)
    : manager_(manager),
      context_(context),
      url_(url),
      handle_state_(handle_state) {
  CHECK(manager_, base::NotFatalUntil::M159);

  // We support sandboxed file system and local file systems on all platforms.
  DCHECK(url_.type() == storage::kFileSystemTypeLocal ||
         url_.type() == storage::kFileSystemTypeTemporary ||
         url_.mount_type() == storage::kFileSystemTypeExternal ||
         url_.type() == storage::kFileSystemTypeTest)
      << url_.type();

  if (url_.is_valid() && url_.mount_type() == storage::kFileSystemTypeLocal &&
      url_.type() == storage::kFileSystemTypeLocal &&
      !url_.local_root_scope().has_value() && url_.path().IsAbsolute()
#if BUILDFLAG(IS_ANDROID)
      && !url_.path().IsContentUri() && !url_.path().IsVirtualDocumentPath()
#endif
      && base::FeatureList::IsEnabled(
             storage::features::kFileSystemAccessLocalRootSymlinkCheck)) {
    url_.SetLocalRootScope(storage::LocalRootScope(url_.path()));
  }

  if (auto* rfh = RenderFrameHost::FromID(context_.frame_id)) {
    outermost_main_frame_id_ = rfh->GetOutermostMainFrame()->GetGlobalId();
    web_contents_ = WebContents::FromRenderFrameHost(rfh)->GetWeakPtr();
  }

  if (ShouldTrackUsage(url_)) {
    DCHECK(url_.mount_type() == storage::kFileSystemTypeLocal ||
           url_.mount_type() == storage::kFileSystemTypeExternal)
        << url_.mount_type();

    if (web_contents_) {
      static_cast<WebContentsImpl*>(web_contents_.get())
          ->IncrementFileSystemAccessHandleCount();
    }
  }
}

FileSystemAccessHandleBase::~FileSystemAccessHandleBase() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (ShouldTrackUsage(url_) && web_contents_) {
    static_cast<WebContentsImpl*>(web_contents_.get())
        ->DecrementFileSystemAccessHandleCount();
  }
}

FileSystemAccessHandleBase::PermissionStatus
FileSystemAccessHandleBase::GetReadPermissionStatus() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // In 3P contexts, user permission prompts are blocked and ambient origin
  // permissions cannot be upgraded. Read access is permitted only if the
  // handle already holds an active `GRANTED` capability minted for explicit
  // Drag & Drop user gestures. Write access remains blocked regardless of
  // grant status.
  const PermissionStatus status = handle_state_.read_grant->GetStatus();
  if (IsThirdPartyContext() && status != PermissionStatus::GRANTED) {
    return PermissionStatus::DENIED;
  }
  return status;
}

base::expected<void, blink::mojom::FileSystemAccessErrorPtr>
FileSystemAccessHandleBase::CheckReadAccess() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // In 3P contexts, accessing non-sandboxed files without an active explicit
  // grant (e.g. from user drop) violates the security boundary and must return
  // `kSecurityError`, mapping to SecurityError in JS.
  if (IsThirdPartyContext() &&
      GetReadPermissionStatus() != PermissionStatus::GRANTED) {
    return base::unexpected(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kSecurityError,
        "Not allowed to access files or directories in a third-party "
        "context."));
  }

  // In 1P contexts, standard permission denial or unprompted state returns
  // `kPermissionDenied`, mapping to `NotAllowedError` in JS.
  if (GetReadPermissionStatus() != PermissionStatus::GRANTED) {
    return base::unexpected(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kPermissionDenied));
  }
  return base::ok();
}

FileSystemAccessHandleBase::PermissionStatus
FileSystemAccessHandleBase::GetWritePermissionStatus() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!base::FeatureList::IsEnabled(
          blink::features::kFileSystemAccessWriteMode)) {
    // It is not currently possible to have write only handles, so no one should
    // call this method. See also:
    // http://wicg.github.io/file-system-access/#api-filesystemhandle-querypermission
    mojo::ReportBadMessage("feature 'FileSystemAccessWriteMode' not enabled");
    NOTREACHED();
  }
  if (IsThirdPartyContext()) {
    return PermissionStatus::DENIED;
  }
  return handle_state_.write_grant->GetStatus();
}

FileSystemAccessHandleBase::PermissionStatus
FileSystemAccessHandleBase::GetReadWritePermissionStatus() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsThirdPartyContext()) {
    return PermissionStatus::DENIED;
  }
  PermissionStatus read_status = GetReadPermissionStatus();
  if (read_status != PermissionStatus::GRANTED) {
    return read_status;
  }

  return handle_state_.write_grant->GetStatus();
}

FileSystemAccessHandleBase::PermissionStatus
FileSystemAccessHandleBase::GetEffectiveWritePermissionStatus() {
  return GetPermissionStatusForMode(
      FileSystemAccessManagerImpl::GetEffectiveWritePermissionMode());
}

// TODO(crbug.com/40276567): Update callers if they only need write permission.
void FileSystemAccessHandleBase::DoGetPermissionStatus(
    blink::mojom::FileSystemAccessPermissionMode mode,
    base::OnceCallback<void(PermissionStatus)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::move(callback).Run(GetPermissionStatusForMode(mode));
}

// TODO(crbug.com/40276567): Update callers if they only need write permission.
void FileSystemAccessHandleBase::DoRequestPermission(
    blink::mojom::FileSystemAccessPermissionMode mode,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr,
                            PermissionStatus)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!base::FeatureList::IsEnabled(
          blink::features::kFileSystemAccessWriteMode) &&
      mode == blink::mojom::FileSystemAccessPermissionMode::kWrite) {
    // Rejects invalid mode at the very beginning.
    mojo::ReportBadMessage("feature 'FileSystemAccessWriteMode' not enabled");
    NOTREACHED();
  }

  if (IsThirdPartyContext()) {
    std::move(callback).Run(
        file_system_access_error::FromStatus(
            blink::mojom::FileSystemAccessStatus::kSecurityError,
            "Not allowed to request permissions in a third-party context."),
        PermissionStatus::DENIED);
    return;
  }

  PermissionStatus current_status = GetPermissionStatusForMode(mode);
  // If we already have a valid permission status, just return that. Also just
  // return the current permission status if this is called from a worker, as we
  // don't support prompting for increased permissions from workers.
  //
  // Currently the worker check here is redundant because there is no way for
  // workers to get File System Access handles. While workers will never be able
  // to call chooseEntries(), they will be able to receive existing handles from
  // windows via postMessage() and IndexedDB.
  if (current_status != PermissionStatus::ASK || context_.is_worker) {
    std::move(callback).Run(file_system_access_error::Ok(), current_status);
    return;
  }

  scoped_refptr<FileSystemAccessPermissionGrant> read_grant =
      handle_state_.read_grant;
  scoped_refptr<FileSystemAccessPermissionGrant> write_grant =
      handle_state_.write_grant;
  const GlobalRenderFrameHostId frame_id = context().frame_id;
  base::WeakPtr<FileSystemAccessHandleBase> weak_this = AsWeakPtr();

  // 1. Request "read"-only permission.
  if (mode == blink::mojom::FileSystemAccessPermissionMode::kRead) {
    read_grant->RequestPermission(
        frame_id,
        FileSystemAccessPermissionGrant::UserActivationState::kRequired,
        base::BindOnce(&FileSystemAccessHandleBase::DidRequestPermission,
                       weak_this, mode, std::move(callback)));
    return;
  }

  // 2. Request "write"-only permission.
  if (mode == blink::mojom::FileSystemAccessPermissionMode::kWrite) {
    write_grant->RequestPermission(
        frame_id,
        FileSystemAccessPermissionGrant::UserActivationState::kRequired,
        base::BindOnce(&FileSystemAccessHandleBase::DidRequestPermission,
                       weak_this, mode, std::move(callback)));
    return;
  }

  // 3. Ask for both read and write permission at the same time, the permission
  // context should coalesce these into one prompt.

  if (base::FeatureList::IsEnabled(
          blink::features::kFileSystemAccessWriteMode)) {
    // When the write mode feature is enabled, we need to check both read and
    // write permission status.
    if (GetReadPermissionStatus() == PermissionStatus::ASK &&
        GetWritePermissionStatus() == PermissionStatus::ASK) {
      read_grant->RequestPermission(
          frame_id,
          FileSystemAccessPermissionGrant::UserActivationState::kRequired,
          base::DoNothing());
      if (!weak_this) {
        return;
      }
      write_grant->RequestPermission(
          frame_id,
          FileSystemAccessPermissionGrant::UserActivationState::kRequired,
          base::BindOnce(&FileSystemAccessHandleBase::DidRequestPermission,
                         weak_this, mode, std::move(callback)));
      return;
    }
    if (GetReadPermissionStatus() == PermissionStatus::ASK) {
      read_grant->RequestPermission(
          frame_id,
          FileSystemAccessPermissionGrant::UserActivationState::kRequired,
          base::BindOnce(&FileSystemAccessHandleBase::DidRequestPermission,
                         weak_this, mode, std::move(callback)));
      return;
    }
    if (GetWritePermissionStatus() == PermissionStatus::ASK) {
      write_grant->RequestPermission(
          frame_id,
          FileSystemAccessPermissionGrant::UserActivationState::kRequired,
          base::BindOnce(&FileSystemAccessHandleBase::DidRequestPermission,
                         weak_this, mode, std::move(callback)));
      return;
    }
    NOTREACHED();
  }

  if (GetReadPermissionStatus() == PermissionStatus::ASK) {
    // Ignore callback for the read permission request; if the request fails,
    // the write permission request probably fails the same way. And we check
    // the final permission status after the permission request completes
    // anyway.
    read_grant->RequestPermission(
        frame_id,
        FileSystemAccessPermissionGrant::UserActivationState::kRequired,
        base::DoNothing());
    if (!weak_this) {
      return;
    }
  }

  // When the standalone write mode feature is disabled, we don't need to
  // check the write permission status as it's always requested with read
  // permission, i.e. only `GetReadWritePermissionStatus()` is valid here, and
  // it must be ASK.
  write_grant->RequestPermission(
      frame_id, FileSystemAccessPermissionGrant::UserActivationState::kRequired,
      base::BindOnce(&FileSystemAccessHandleBase::DidRequestPermission,
                     weak_this, mode, std::move(callback)));
  // Both read & write permission is either granted or denied at this point.
}

void FileSystemAccessHandleBase::DidRequestPermission(
    blink::mojom::FileSystemAccessPermissionMode mode,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr,
                            PermissionStatus)> callback,
    FileSystemAccessPermissionGrant::PermissionRequestOutcome outcome) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  using Outcome = FileSystemAccessPermissionGrant::PermissionRequestOutcome;
  switch (outcome) {
    case Outcome::kInvalidFrame:
    case Outcome::kThirdPartyContext:
      std::move(callback).Run(
          file_system_access_error::FromStatus(
              blink::mojom::FileSystemAccessStatus::kSecurityError,
              "Not allowed to request permissions in a third-party context."),
          GetPermissionStatusForMode(mode));
      return;
    case Outcome::kNoUserActivation:
      std::move(callback).Run(
          file_system_access_error::FromStatus(
              blink::mojom::FileSystemAccessStatus::kSecurityError,
              "User activation is required to request permissions."),
          GetPermissionStatusForMode(mode));
      return;
    case Outcome::kBlockedByContentSetting:
    case Outcome::kUserGranted:
    case Outcome::kUserDenied:
    case Outcome::kUserDismissed:
    case Outcome::kRequestAborted:
    case Outcome::kGrantedByContentSetting:
    case Outcome::kGrantedByPersistentPermission:
    case Outcome::kGrantedByAncestorPersistentPermission:
    case Outcome::kGrantedByRestorePrompt:
      std::move(callback).Run(file_system_access_error::Ok(),
                              GetPermissionStatusForMode(mode));
      return;
  }
  NOTREACHED();
}

void FileSystemAccessHandleBase::DoMove(
    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
        destination_directory,
    const std::string& new_entry_name,
    bool has_transient_user_activation,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(GetEffectiveWritePermissionStatus(),
           blink::mojom::PermissionStatus::GRANTED, base::NotFatalUntil::M159);

  manager()->ResolveTransferToken(
      std::move(destination_directory),
      base::BindOnce(&FileSystemAccessHandleBase::DidResolveTokenToMove,
                     AsWeakPtr(), new_entry_name, has_transient_user_activation,
                     std::move(callback)));
}

FileSystemAccessHandleBase::RenamePermission
FileSystemAccessHandleBase::GetRenamePermission(
    const std::string& new_entry_name,
    const bool has_transient_user_activation,
    const storage::FileSystemURL destination_url) {
  if (destination_url.type() ==
      storage::FileSystemType::kFileSystemTypeTemporary) {
    // For OPFS files, rename with overwrite permission is always allowed.
    return RenamePermission::kAllowOverwrite;
  }

  // 1. Check write permission to the target file.
  CHECK_NE(url().type(), storage::FileSystemType::kFileSystemTypeTemporary);
  SharedHandleState destination_shared_handle_state =
      manager()->GetSharedHandleStateForNonSandboxedPath(
          content::PathInfo(destination_url.virtual_path(), new_entry_name),
          context().storage_key, GetHandleType(),
          // TODO(crbug.com/545006893): Rename queries write_grant and should
          // use AccessTrigger::kProgrammaticWrite rather than
          // kProgrammaticRead. This CL is a pure refactoring so we avoid making
          // behavioral changes here; this will be addressed in a follow-up CL.
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead);

  if (destination_shared_handle_state.write_grant->GetStatus() ==
      PermissionStatus::GRANTED) {
    // When write access to the target file is granted, rename with overwrite
    // permission is allowed, regardless of the flag.
    return RenamePermission::kAllowOverwrite;
  }

  // 2. Determine if we need to check parent directory write permission.
  // Legacy Behavior (flag off): allow gesture bypass.
  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessRenameRequiresParentWritePermission)) {
    return has_transient_user_activation
               ? RenamePermission::kAllowRenameWithoutOverwrite
               : RenamePermission::kDeny;
  }
  // New behavior (flag on): since we don't have write permission to the target
  // file, write permission to the parent directory is required to rename the
  // file. We no longer need to check user activation, because user activation
  // was introduced as a fallback security mitigation instead of requiring
  // parent directory write permission, in order to avoid silent renaming in the
  // background.
  bool should_check_parent_directory_permission = true;
  // If `kOnlyInHomedir` is true, the parent directory write permission check is
  // restricted to the home directory.
  if (features::kOnlyInHomedir.Get()) {
    // When the param is set to true, check the parent directory access only
    // when the destination is in home directory.
    base::FilePath home_dir;
    if (base::PathService::Get(base::DIR_HOME, &home_dir)) {
      base::FilePath parent_dir = destination_url.path().DirName();
      should_check_parent_directory_permission =
          home_dir.IsParent(parent_dir) || (home_dir == parent_dir);
    }
  }

  // 3. Perform the appropriate permission check.
  if (should_check_parent_directory_permission) {
    SharedHandleState parent_shared_handle_state =
        manager()->GetSharedHandleStateForNonSandboxedPath(
            content::PathInfo(
                destination_url.type() == storage::kFileSystemTypeExternal
                    ? PathType::kExternal
                    : PathType::kLocal,
                destination_url.path().DirName()),
            context().storage_key,
            FileSystemAccessPermissionContext::HandleType::kDirectory,
            // TODO(crbug.com/545006893): Rename queries write_grant and should
            // use AccessTrigger::kProgrammaticWrite rather than
            // kProgrammaticRead. This CL is a pure refactoring so we avoid
            // making behavioral changes here; this will be addressed in a
            // follow-up CL.
            FileSystemAccessPermissionContext::AccessTrigger::
                kProgrammaticRead);

    if (parent_shared_handle_state.write_grant->GetStatus() ==
        PermissionStatus::GRANTED) {
      // Parent directory permission is granted.
      return RenamePermission::kAllowOverwrite;
    } else {
      return RenamePermission::kDeny;
    }
  } else {
    // Flag on with `kOnlyHomedir` true, but the destination is not in the
    // homedir. Allow gesture bypass.
    CHECK(features::kOnlyInHomedir.Get());
    if (!has_transient_user_activation) {
      return RenamePermission::kDeny;
    } else {
      return RenamePermission::kAllowRenameWithoutOverwrite;
    }
  }
}

void FileSystemAccessHandleBase::DoRename(
    const std::string& new_entry_name,
    bool has_transient_user_activation,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // To get this far, we must have write access to the entry being moved.
  CHECK_EQ(GetEffectiveWritePermissionStatus(),
           blink::mojom::PermissionStatus::GRANTED, base::NotFatalUntil::M159);

  if (!manager()->IsSafePathComponent(url().type(), new_entry_name)) {
    std::move(callback).Run(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kInvalidArgument));
    return;
  }

  auto sibling_safe_name =
      base::SafeBaseName::Create(storage::StringToFilePath(new_entry_name));
  CHECK(sibling_safe_name.has_value());
  storage::FileSystemURL destination_url =
      url().CreateSibling(*sibling_safe_name);
#if BUILDFLAG(IS_ANDROID)
  // Android Content-URIs do not support CreateSibling().
  if (!destination_url.is_valid()) {
    CHECK(url().path().IsContentUri());
    std::move(callback).Run(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kInvalidModificationError));
    return;
  }
#endif
  CHECK(destination_url.is_valid());

  RenamePermission permission = GetRenamePermission(
      new_entry_name, has_transient_user_activation, destination_url);
  if (permission == RenamePermission::kDeny) {
    CHECK_NE(destination_url.type(), storage::kFileSystemTypeTemporary);
    std::move(callback).Run(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kPermissionDenied));
    return;
  }

  const bool has_overwrite_permission =
      permission == RenamePermission::kAllowOverwrite;
  PrepareForMove(std::move(destination_url), has_overwrite_permission,
                 has_transient_user_activation, std::move(callback));
}

void FileSystemAccessHandleBase::DidResolveTokenToMove(
    const std::string& new_entry_name,
    bool has_transient_user_activation,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
    FileSystemAccessTransferTokenImpl* resolved_destination_directory) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (!resolved_destination_directory ||
      resolved_destination_directory->origin() !=
          context_.storage_key.origin()) {
    std::move(callback).Run(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kInvalidArgument));
    return;
  }

  if (resolved_destination_directory->type() !=
      FileSystemAccessPermissionContext::HandleType::kDirectory) {
    mojo::ReportBadMessage(
        "FileSystemHandle::move() was passed a token which is not a directory");
    std::move(callback).Run(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kInvalidArgument));
    return;
  }

  if (!manager()->IsSafePathComponent(
          resolved_destination_directory->url().type(), new_entry_name)) {
    std::move(callback).Run(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kInvalidArgument));
    return;
  }

  std::unique_ptr<FileSystemAccessDirectoryHandleImpl> dir_handle =
      resolved_destination_directory->CreateDirectoryHandle(context_);

  // Must have write access to the target directory for cross-directory moves.
  bool has_write_access_to_parent =
      dir_handle->GetEffectiveWritePermissionStatus() ==
      blink::mojom::PermissionStatus::GRANTED;
  if (!has_write_access_to_parent) {
    std::move(callback).Run(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kPermissionDenied));
    return;
  }

  // Moving into a readable directory would make the entry readable through that
  // directory's read grant. Require read access to the source so an entry whose
  // read grant was revoked (e.g. by remove()) cannot regain read access this
  // way. See crbug.com/523741272.
  if (dir_handle->GetReadPermissionStatus() ==
          blink::mojom::PermissionStatus::GRANTED &&
      GetReadPermissionStatus() != blink::mojom::PermissionStatus::GRANTED) {
    std::move(callback).Run(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kPermissionDenied));
    return;
  }

  storage::FileSystemURL dest_url;
  blink::mojom::FileSystemAccessErrorPtr error =
      dir_handle->GetChildURL(new_entry_name, &dest_url);
  if (error != file_system_access_error::Ok()) {
    std::move(callback).Run(std::move(error));
    return;
  }

  // Disallow moving a directory into itself or one of its descendants.
  if (url().path().IsParent(dest_url.path())) {
    std::move(callback).Run(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kInvalidModificationError));
    return;
  }

  // Disallow moves either to or from a sandboxed file system.
  if (url().type() != dest_url.type() &&
      (url().type() == storage::FileSystemType::kFileSystemTypeTemporary ||
       dest_url.type() == storage::FileSystemType::kFileSystemTypeTemporary)) {
    std::move(callback).Run(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kInvalidModificationError));
    return;
  }

  PrepareForMove(std::move(dest_url), has_write_access_to_parent,
                 has_transient_user_activation, std::move(callback));
}

void FileSystemAccessHandleBase::PrepareForMove(
    storage::FileSystemURL destination_url,
    bool has_overwrite_permission,
    bool has_transient_user_activation,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // The file can only be moved if we can acquire exclusive locks to both the
  // source and destination URLs.
  const bool take_destination_lock = destination_url != url();
  auto barrier_callback = base::BarrierCallback<scoped_refptr<LockHandle>>(
      take_destination_lock ? 2 : 1,
      base::BindOnce(&FileSystemAccessHandleBase::DidTakeMoveLocks, AsWeakPtr(),
                     destination_url, has_transient_user_activation,
                     has_overwrite_permission, std::move(callback)));

  manager()->TakeLock(context(), url(), manager()->GetExclusiveLockType(),
                      barrier_callback);
  if (take_destination_lock) {
    manager()->TakeLock(context(), destination_url,
                        manager()->GetExclusiveLockType(), barrier_callback);
  }
}

void FileSystemAccessHandleBase::DidTakeMoveLocks(
    storage::FileSystemURL destination_url,
    bool has_transient_user_activation,
    bool has_overwrite_permission,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
    std::vector<scoped_refptr<LockHandle>> locks) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  const auto& source_lock = locks[0];
  if (!source_lock) {
    std::move(callback).Run(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kNoModificationAllowedError,
        base::StrCat(
            {"Failed to move ", GetURLDisplayName(url()),
             ". A FileSystemHandle cannot be moved while it is locked."})));
    return;
  }
  if (locks.size() > 1 && !locks[1]) {
    std::move(callback).Run(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kNoModificationAllowedError,
        base::StrCat({"Failed to move ", GetURLDisplayName(url()), " to ",
                      GetURLDisplayName(destination_url),
                      ". A FileSystemHandle cannot be moved to a destination "
                      "which is locked."})));
    return;
  }

  if (destination_url != url() &&
      base::FeatureList::IsEnabled(
          features::kFileSystemAccessRemoveAndMoveSourceBlocklistCheck)) {
    RunWithSensitiveEntryAccess(
        url(), /*display_name=*/"", GetHandleType(),
        AccessTrigger::kProgrammaticWrite,
        base::BindOnce(&FileSystemAccessHandleBase::
                           VerifyDestinationSensitiveEntryAccessForMove,
                       AsWeakPtr(), destination_url, has_overwrite_permission,
                       has_transient_user_activation, std::move(locks)),
        base::BindOnce(&RunSecurityError), std::move(callback));
    return;
  }

  VerifyDestinationSensitiveEntryAccessForMove(
      std::move(destination_url), has_overwrite_permission,
      has_transient_user_activation, std::move(locks), std::move(callback));
}

void FileSystemAccessHandleBase::VerifyDestinationSensitiveEntryAccessForMove(
    storage::FileSystemURL destination_url,
    bool has_overwrite_permission,
    bool has_transient_user_activation,
    std::vector<scoped_refptr<LockHandle>> locks,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Request a sensitive entry access check which will decide if the destination
  // path should be allowed or blocked, and may spawn a confirmation UI.
  RunWithSensitiveEntryAccess(
      destination_url, /*display_name=*/"", GetHandleType(),
      // TODO(crbug.com/545006893): Move currently passes kSave because the
      // move operation will save the file, but it can spawn unexpected
      // interactive UI dialogs when blocked. Revisit transitioning this to a
      // programmatic write trigger or suppressing dialogs for programmatic
      // moves. This CL is a pure refactoring so we avoid making behavioral
      // changes here.
      AccessTrigger::kSave,
      base::BindOnce(
          &FileSystemAccessHandleBase::DidVerifySensitiveEntryAccessForMove,
          AsWeakPtr(), destination_url, has_overwrite_permission,
          has_transient_user_activation, std::move(locks)),
      base::BindOnce([](base::OnceCallback<void(
                            blink::mojom::FileSystemAccessErrorPtr)> callback) {
        std::move(callback).Run(file_system_access_error::FromStatus(
            blink::mojom::FileSystemAccessStatus::kInvalidArgument));
      }),
      std::move(callback));
}

void FileSystemAccessHandleBase::DidVerifySensitiveEntryAccessForMove(
    storage::FileSystemURL destination_url,
    bool has_overwrite_permission,
    bool has_transient_user_activation,
    std::vector<scoped_refptr<LockHandle>> locks,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Confirm that the source entry still exists and matches this handle's type
  // while the exclusive lock on `url()` is held.
  auto exists_operation =
      GetHandleType() == HandleType::kDirectory
          ? &storage::FileSystemOperationRunner::DirectoryExists
          : &storage::FileSystemOperationRunner::FileExists;
  manager()->DoFileSystemOperation(
      FROM_HERE, exists_operation,
      base::BindOnce(&FileSystemAccessHandleBase::DidConfirmSourceExistsForMove,
                     AsWeakPtr(), std::move(destination_url),
                     has_overwrite_permission, has_transient_user_activation,
                     std::move(locks), std::move(callback)),
      url());
}

void FileSystemAccessHandleBase::DidConfirmSourceExistsForMove(
    storage::FileSystemURL destination_url,
    bool has_overwrite_permission,
    bool has_transient_user_activation,
    std::vector<scoped_refptr<LockHandle>> locks,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
    base::File::Error result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (result != base::File::FILE_OK) {
    locks.clear();
    std::move(callback).Run(file_system_access_error::FromFileError(result));
    return;
  }

  // Moving a directory also moves every entry under it, while only
  // `destination_url` itself passed the sensitive entry check above. Validate
  // each descendant's destination path so a move cannot create a write-blocked
  // path such as `.git/config` (crbug.com/580389132). Exclusive move locks
  // block writes, moves, and removals under `url()` in the meantime. Creating
  // an entry takes no lock, so empty files and directories can still appear,
  // but any later write into them is checked.
  if (GetHandleType() == HandleType::kDirectory && url() != destination_url &&
      manager()->permission_context() &&
      base::FeatureList::IsEnabled(
          features::kFileSystemAccessWriteBlocklistCheck) &&
      IsMatchedByPath(destination_url)) {
    // Fail closed when the source cannot be listed by path, such as an
    // external path or an Android content URI.
    if (!IsMatchedByPath(url())) {
      DidVerifyMoveDescendants(std::move(destination_url),
                               has_overwrite_permission,
                               has_transient_user_activation, std::move(locks),
                               std::move(callback), /*allowed=*/false);
      return;
    }
    base::FilePath destination_path = destination_url.path();
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&GetMovedDescendants, url().path(),
                       std::move(destination_path)),
        base::BindOnce(
            &ConfirmSensitiveEntriesAccess, AsWeakPtr(),
            base::BindOnce(
                &FileSystemAccessHandleBase::DidVerifyMoveDescendants,
                AsWeakPtr(), std::move(destination_url),
                has_overwrite_permission, has_transient_user_activation,
                std::move(locks), std::move(callback))));
    return;
  }

  DidVerifyMoveDescendants(std::move(destination_url), has_overwrite_permission,
                           has_transient_user_activation, std::move(locks),
                           std::move(callback), /*allowed=*/true);
}

void FileSystemAccessHandleBase::DidVerifyMoveDescendants(
    storage::FileSystemURL destination_url,
    bool has_overwrite_permission,
    bool has_transient_user_activation,
    std::vector<scoped_refptr<LockHandle>> locks,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
    bool allowed) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (!allowed) {
    locks.clear();
    std::move(callback).Run(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kInvalidArgument));
    return;
  }

  // Only allow overwriting moves if we have write access to the destination or
  // the parent directory write permission.
  if (has_overwrite_permission) {
    DoPerformMoveOperation(destination_url, std::move(locks),
                           has_transient_user_activation, std::move(callback));
    return;
  }

  // TODO(crbug.com/40198034): Use DirectoryExists() for directory moves.
  manager()->DoFileSystemOperation(
      FROM_HERE, &storage::FileSystemOperationRunner::FileExists,
      base::BindOnce(
          &FileSystemAccessHandleBase::ConfirmMoveWillNotOverwriteDestination,
          AsWeakPtr(), destination_url, std::move(locks),
          has_transient_user_activation, std::move(callback)),
      destination_url);
}

void FileSystemAccessHandleBase::ConfirmMoveWillNotOverwriteDestination(
    const storage::FileSystemURL& destination_url,
    std::vector<scoped_refptr<LockHandle>> locks,
    bool has_transient_user_activation,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
    base::File::Error result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (result == base::File::FILE_OK ||
      result == base::File::FILE_ERROR_EXISTS ||
      result == base::File::FILE_ERROR_NOT_EMPTY ||
      result == base::File::FILE_ERROR_NOT_A_FILE ||
      result == base::File::FILE_ERROR_INVALID_OPERATION) {
    locks.clear();
    std::move(callback).Run(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kInvalidModificationError));
    return;
  }

  DoPerformMoveOperation(destination_url, std::move(locks),
                         has_transient_user_activation, std::move(callback));
}

void FileSystemAccessHandleBase::DoPerformMoveOperation(
    const storage::FileSystemURL& destination_url,
    std::vector<scoped_refptr<LockHandle>> locks,
    bool has_transient_user_activation,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto file_system_access_safe_move_helper =
      std::make_unique<FileSystemAccessSafeMoveHelper>(
          manager()->AsWeakPtr(), context(), url(), destination_url,
          storage::FileSystemOperation::CopyOrMoveOptionSet(),
          GetContentClient()->browser()->GetQuarantineConnectionCallback(),
          has_transient_user_activation, web_contents(),
          outermost_main_frame_id());
  // Allows the unique pointer to be bound to the callback so the helper stays
  // alive until the operation completes.
  FileSystemAccessSafeMoveHelper* raw_helper =
      file_system_access_safe_move_helper.get();
  raw_helper->Start(base::BindOnce(
      &FileSystemAccessHandleBase::DidMove, AsWeakPtr(), destination_url,
      std::move(locks), std::move(file_system_access_safe_move_helper),
      std::move(callback)));
}

void FileSystemAccessHandleBase::DidMove(
    storage::FileSystemURL destination_url,
    std::vector<scoped_refptr<LockHandle>> locks,
    std::unique_ptr<FileSystemAccessSafeMoveHelper> /*move_helper*/,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
    blink::mojom::FileSystemAccessErrorPtr result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (result->status == blink::mojom::FileSystemAccessStatus::kOk) {
    // TODO(crbug.com/40790187): Update permission grants appropriately when
    // moving into/out of the OPFS. Current state:
    // - Moving out of the OPFS: the destination directory is guaranteed to have
    //   write permission. We _should_ update `handle_state_` to point to this
    //   directory, but it technically works as-is.
    // - Moving into the OPFS: we leave a dangling permission grant at the old
    //   path. We should clean this up, but since it's effectively a remove()
    //   this isn't the worst behavior for now.
    if (ShouldTrackUsage(url_) && ShouldTrackUsage(destination_url) &&
        manager()->permission_context()) {
      manager()->permission_context()->NotifyEntryMoved(
          context_.storage_key.origin(), content::PathInfo(url_.path()),
          content::PathInfo(destination_url.path()));
    }

    url_ = std::move(destination_url);
  }

  // Destroy locks so they are released by the time the callback runs.
  locks.clear();

  std::move(callback).Run(std::move(result));
}

void FileSystemAccessHandleBase::DoRemove(
    const storage::FileSystemURL& url,
    bool recurse,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(GetEffectiveWritePermissionStatus(),
           blink::mojom::PermissionStatus::GRANTED, base::NotFatalUntil::M159);

  // A locked file cannot be removed. Acquire a lock and release it after the
  // remove operation completes.
  manager()->TakeLock(
      context(), url, manager()->GetExclusiveLockType(),
      base::BindOnce(&FileSystemAccessHandleBase::DidTakeRemoveLock,
                     AsWeakPtr(), url, recurse, std::move(callback)));
}

void FileSystemAccessHandleBase::DidTakeRemoveLock(
    const storage::FileSystemURL& url,
    bool recurse,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
    scoped_refptr<LockHandle> lock) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!lock) {
    std::move(callback).Run(file_system_access_error::FromStatus(
        blink::mojom::FileSystemAccessStatus::kNoModificationAllowedError));
    return;
  }

  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessRemoveAndMoveSourceBlocklistCheck) ||
      !manager()->permission_context() ||
      // Skip non-local mounts (such as ChromeOS DriveFS/FSP/ARC and OPFS)
      // to avoid an extra `GetMetadata` round trip on paths the blocklist
      // immediately allows.
      url.type() != storage::FileSystemType::kFileSystemTypeLocal) {
    PerformRemove(url, recurse, std::move(lock), std::move(callback));
    return;
  }

  if (url == url_) {
    RunWithSensitiveEntryAccess(
        url, /*display_name=*/"", GetHandleType(),
        AccessTrigger::kProgrammaticWrite,
        base::BindOnce(&FileSystemAccessHandleBase::PerformRemove, AsWeakPtr(),
                       url, recurse, std::move(lock)),
        base::BindOnce(&RunSecurityError), std::move(callback));
    return;
  }

  // Resolve the child's entry type while holding `lock` so blocklist rules
  // that distinguish files from directories (such as `*/.git` allowlists)
  // are evaluated accurately and cannot race with concurrent swaps.
  manager()->DoFileSystemOperation(
      FROM_HERE, &storage::FileSystemOperationRunner::GetMetadata,
      base::BindOnce(&FileSystemAccessHandleBase::OnGotRemoveEntryMetadata,
                     AsWeakPtr(), url, recurse, std::move(lock),
                     std::move(callback)),
      url,
      storage::FileSystemOperation::GetMetadataFieldSet(
          {storage::FileSystemOperation::GetMetadataField::kIsDirectory}));
}

void FileSystemAccessHandleBase::OnGotRemoveEntryMetadata(
    const storage::FileSystemURL& url,
    bool recurse,
    scoped_refptr<LockHandle> lock,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
    base::File::Error result,
    const base::File::Info& file_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (result != base::File::FILE_OK) {
    lock.reset();
    std::move(callback).Run(file_system_access_error::FromFileError(result));
    return;
  }

  RunWithSensitiveEntryAccess(
      url, /*display_name=*/"",
      file_info.is_directory ? HandleType::kDirectory : HandleType::kFile,
      AccessTrigger::kProgrammaticWrite,
      base::BindOnce(&FileSystemAccessHandleBase::PerformRemove, AsWeakPtr(),
                     url, recurse, std::move(lock)),
      base::BindOnce(&RunSecurityError), std::move(callback));
}

void FileSystemAccessHandleBase::PerformRemove(
    const storage::FileSystemURL& url,
    bool recurse,
    scoped_refptr<LockHandle> lock,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Bind the `lock` to the Remove callback to guarantee the lock is held until
  // the operation completes.
  auto wrapped_callback =
      base::BindOnce(&FileSystemAccessHandleBase::DidRemove, AsWeakPtr(), url,
                     recurse, std::move(lock), std::move(callback));

  manager()->DoFileSystemOperation(FROM_HERE,
                                   &storage::FileSystemOperationRunner::Remove,
                                   std::move(wrapped_callback), url, recurse);
}

void FileSystemAccessHandleBase::DidRemove(
    const storage::FileSystemURL& url,
    bool recurse,
    scoped_refptr<FileSystemAccessLockManager::LockHandle> lock,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
    base::File::Error result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Recursive removal can partially succeed and then return an error.
  // See crbug.com/421690393 and crbug.com/553267148.
  if (base::FeatureList::IsEnabled(
          blink::features::kFileSystemAccessRevokeReadOnRemove) &&
      (result == base::File::FILE_OK || recurse) &&
      manager()->permission_context() && ShouldTrackUsage(url_)) {
    manager()->permission_context()->NotifyEntryRemovalAttempted(
        context_.storage_key.origin(), PathInfo(url.path()));
  }

  // Destroy lock so it is released by the time the callback runs.
  lock.reset();
  std::move(callback).Run(file_system_access_error::FromFileError(result));
}

void FileSystemAccessHandleBase::DoGetCloudIdentifiers(
    ContentBrowserClient::GetCloudIdentifiersCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (!base::FeatureList::IsEnabled(
          blink::features::kFileSystemAccessGetCloudIdentifiers)) {
    mojo::ReportBadMessage(
        "feature 'FileSystemAccessGetCloudIdentifiers' not enabled");
    std::move(callback).Run(
        file_system_access_error::FromStatus(
            blink::mojom::FileSystemAccessStatus::kSecurityError),
        {});
    return;
  }

  if (auto read_access = CheckReadAccess(); !read_access.has_value()) {
    std::move(callback).Run(std::move(read_access.error()), {});
    return;
  }

  GetContentClient()->browser()->GetCloudIdentifiers(url_, GetHandleType(),
                                                     std::move(callback));
}

// Calculates the parent URL fom current context, propagating any
// storage bucket overrides from the child.
storage::FileSystemURL FileSystemAccessHandleBase::GetParentURL() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  const storage::FileSystemURL child = url();
  storage::FileSystemURL parent =
      file_system_context()->CreateCrackedFileSystemURL(
          child.storage_key(), child.mount_type(),
          storage::VirtualPath::DirName(child.virtual_path()));
  if (child.bucket()) {
    parent.SetBucket(child.bucket().value());
  }
  return parent;
}

void FileSystemAccessHandleBase::MaybeNotifyEntryModified(
    const storage::FileSystemURL& url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (base::FeatureList::IsEnabled(
          blink::features::kFileSystemAccessRevokeReadOnRemove) &&
      manager()->permission_context() && ShouldTrackUsage(url)) {
    manager()->permission_context()->NotifyEntryModified(
        context().storage_key.origin(), PathInfo(url.path()));
  }
}

FileSystemAccessHandleBase::PermissionStatus
FileSystemAccessHandleBase::GetPermissionStatusForMode(
    blink::mojom::FileSystemAccessPermissionMode mode) {
  switch (mode) {
    case blink::mojom::FileSystemAccessPermissionMode::kRead:
      return GetReadPermissionStatus();
    case blink::mojom::FileSystemAccessPermissionMode::kReadWrite:
      return GetReadWritePermissionStatus();
    case blink::mojom::FileSystemAccessPermissionMode::kWrite:
      return GetWritePermissionStatus();
  }
}

bool FileSystemAccessHandleBase::IsThirdPartyContext() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return IsThirdPartyContext(url_, context_);
}

// static
bool FileSystemAccessHandleBase::IsThirdPartyContext(
    const storage::FileSystemURL& url,
    const BindingContext& context) {
  return url.type() != storage::kFileSystemTypeTemporary &&
         context.is_third_party_context;
}

}  // namespace content
