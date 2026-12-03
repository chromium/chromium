// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_FILE_SYSTEM_ACCESS_FILE_SYSTEM_ACCESS_HANDLE_BASE_H_
#define CONTENT_BROWSER_FILE_SYSTEM_ACCESS_FILE_SYSTEM_ACCESS_HANDLE_BASE_H_

#include "base/feature_list.h"
#include "base/files/file.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "content/browser/file_system_access/file_system_access_error.h"
#include "content/browser/file_system_access/file_system_access_lock_manager.h"
#include "content/browser/file_system_access/file_system_access_manager_impl.h"
#include "content/browser/file_system_access/file_system_access_transfer_token_impl.h"
#include "content/common/content_export.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/file_system_access_permission_context.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "storage/browser/file_system/file_system_url.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_cloud_identifier.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_error.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_permission_mode.mojom.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom.h"

namespace storage {
class FileSystemContext;
}  // namespace storage

namespace content {

class WebContents;
class FileSystemAccessSafeMoveHelper;

// Base class for File and Directory handle implementations. Holds data that is
// common to both and (will) deal with functionality that is common as well,
// such as permission requests. Instances of this class should be owned by the
// FileSystemAccessManagerImpl instance passed in to the constructor.
//
// This class is not thread safe, all methods must be called from the same
// sequence. That sequence also has to be the same sequence on which the
// FileSystemAccessPermissionContext expects to be interacted with, which
// is the UI thread.
class CONTENT_EXPORT FileSystemAccessHandleBase {
 public:
  using BindingContext = FileSystemAccessManagerImpl::BindingContext;
  using SharedHandleState = FileSystemAccessManagerImpl::SharedHandleState;
  using PermissionStatus = blink::mojom::PermissionStatus;
  using SensitiveEntryResult =
      FileSystemAccessPermissionContext::SensitiveEntryResult;
  using HandleType = FileSystemAccessPermissionContext::HandleType;
  using AccessTrigger = FileSystemAccessPermissionContext::AccessTrigger;

  FileSystemAccessHandleBase(FileSystemAccessManagerImpl* manager,
                             const BindingContext& context,
                             const storage::FileSystemURL& url,
                             const SharedHandleState& handle_state);
  FileSystemAccessHandleBase(const FileSystemAccessHandleBase&) = delete;
  FileSystemAccessHandleBase& operator=(const FileSystemAccessHandleBase&) =
      delete;
  virtual ~FileSystemAccessHandleBase();

  const storage::FileSystemURL& url() const { return url_; }
  const SharedHandleState& handle_state() const { return handle_state_; }
  const BindingContext& context() const { return context_; }
  base::WeakPtr<WebContents> web_contents() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return web_contents_;
  }
  GlobalRenderFrameHostId outermost_main_frame_id() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return outermost_main_frame_id_;
  }
  FileSystemAccessManagerImpl* manager() const { return manager_; }
  storage::FileSystemContext* file_system_context() const {
    return manager()->context();
  }

  // Returns the permission status for reading. This does not check the write
  // permission status.
  PermissionStatus GetReadPermissionStatus();
  // Returns the permission status for writing. This does not check the read
  // permission status.
  PermissionStatus GetWritePermissionStatus();
  // TODO(crbug.com/40276567): Update call sites to use
  // `GetWritePermissionStatus()` if appropriate. Returns the permission status
  // for reading and writing.
  PermissionStatus GetReadWritePermissionStatus();

  // Checks whether the handle currently allows read operations. Returns
  // base::ok() if read access is permitted, or an error status on failure.
  //
  // Distinction from `GetReadPermissionStatus()`:
  // - `GetReadPermissionStatus()` queries only whether the underlying
  //   permission grant is GRANTED, ASK, or DENIED.
  // - `CheckReadAccess()` is the authorization check for actual read
  //   operations (e.g. AsBlob, GetEntries). A GRANTED status from
  //   `GetReadPermissionStatus()` is necessary but not always sufficient: read
  //   operations may still be blocked by broader context or security
  //   constraints even when the underlying grant is GRANTED. Callers
  //   executing read operations should always call `CheckReadAccess()`.
  // - Use `DoGetPermissionStatus()` to handle the renderer's
  //   `queryPermission()` API call.
  base::expected<void, blink::mojom::FileSystemAccessErrorPtr>
  CheckReadAccess();

  // Checks whether a file system URL and binding context represent a
  // non-sandboxed file system path bound to a third-party execution context.
  // Sandboxed file systems (OPFS) are partitioned by storage key and exempt
  // from third-party restrictions.
  static bool IsThirdPartyContext(const storage::FileSystemURL& url,
                                  const BindingContext& context);
  storage::FileSystemURL GetParentURLForTesting() { return GetParentURL(); }

  // Implementation for the GetPermissionStatus method in the
  // blink::mojom::FileSystemAccessFileHandle and DirectoryHandle interfaces.
  void DoGetPermissionStatus(
      blink::mojom::FileSystemAccessPermissionMode mode,
      base::OnceCallback<void(PermissionStatus)> callback);
  // Implementation for the RequestPermission method in the
  // blink::mojom::FileSystemAccessFileHandle and DirectoryHandle interfaces.
  void DoRequestPermission(
      blink::mojom::FileSystemAccessPermissionMode mode,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr,
                              PermissionStatus)> callback);

  // TODO(crbug.com/40198034): Implement move and rename for directory handles.
  // Implementation for the Move method in the
  // blink::mojom::FileSystemAccessFileHandle and DirectoryHandle interfaces.
  void DoMove(mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
                  destination_directory,
              const std::string& new_entry_name,
              bool has_transient_user_activation,
              base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)>
                  callback);
  // Implementation for the Rename method in the
  // blink::mojom::FileSystemAccessFileHandle and DirectoryHandle interfaces.
  void DoRename(const std::string& new_entry_name,
                bool has_transient_user_activation,
                base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)>
                    callback);

  // Implementation for the Remove and RemoveEntry methods in the
  // blink::mojom::FileSystemAccessFileHandle and DirectoryHandle interfaces.
  void DoRemove(const storage::FileSystemURL& url,
                bool recurse,
                base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)>
                    callback);
  void DidTakeRemoveLock(
      const storage::FileSystemURL& url,
      bool recurse,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
      scoped_refptr<FileSystemAccessLockManager::LockHandle> lock);

  // Implementation for the `GetCloudIdentifiers` method in the
  // `blink::mojom::FileSystemAccessFileHandle` and `DirectoryHandle`
  // interfaces.
  void DoGetCloudIdentifiers(
      ContentBrowserClient::GetCloudIdentifiersCallback callback);

  // Invokes `callback`, possibly after first requesting the permission
  // `permission_to_request`.
  // If permission is granted, `callback` is invoked with `callback_arg`.
  // If permission is not granted, `no_permission_callback` is invoked with an
  // error and `callback_arg`.
  // The callbacks can be invoked synchronously.
  template <typename CallbackArgType>
  void RunWithPermission(
      blink::mojom::FileSystemAccessPermissionMode permission_to_request,
      base::OnceCallback<void(CallbackArgType)> callback,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr,
                              CallbackArgType)> no_permission_callback,
      CallbackArgType callback_arg);

 protected:
  virtual base::WeakPtr<FileSystemAccessHandleBase> AsWeakPtr() = 0;

  // Returns the handle type (`kFile` or `kDirectory`) represented by `this`.
  virtual HandleType GetHandleType() const = 0;

  // Checks whether the handle represents a non-sandboxed file system path
  // bound to a third-party execution context. Sandboxed file systems (OPFS)
  // are partitioned by storage key and exempt from third-party restrictions.
  bool IsThirdPartyContext() const;

  // Returns the effective write permission status.
  // This currently returns permission status for kReadWrite, but will switch to
  // the one for kWrite only when the FileSystemAccessWriteMode feature is fully
  // rolled out.
  PermissionStatus GetEffectiveWritePermissionStatus();

  // Calls NotifyEntryModified on the permission context for a given file, if
  // the kFileSystemAccessRevokeReadOnRemove feature is enabled.
  // See crbug.com/421690393.
  void MaybeNotifyEntryModified(const storage::FileSystemURL& url);

  enum class RenamePermission {
    kDeny,
    kAllowOverwrite,
    kAllowRenameWithoutOverwrite,
  };

  RenamePermission GetRenamePermission(
      const std::string& new_entry_name,
      const bool has_transient_user_activation,
      const storage::FileSystemURL destination_url);

  // Invokes `callback` with `callback_arg` if sensitive entry access to `url`
  // is allowed. If blocked, `blocked_callback` is invoked with `callback_arg`.
  // The callbacks can be invoked synchronously.
  template <typename CallbackArgType>
  void RunWithSensitiveEntryAccess(
      const storage::FileSystemURL& url,
      const std::string& display_name,
      HandleType handle_type,
      AccessTrigger access_trigger,
      base::OnceCallback<void(CallbackArgType)> callback,
      base::OnceCallback<void(CallbackArgType)> blocked_callback,
      CallbackArgType callback_arg);

  SEQUENCE_CHECKER(sequence_checker_);

 private:
  storage::FileSystemURL GetParentURL();
  void DidRequestPermission(
      blink::mojom::FileSystemAccessPermissionMode mode,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr,
                              PermissionStatus)> callback,
      FileSystemAccessPermissionGrant::PermissionRequestOutcome outcome);

  void DidResolveTokenToMove(
      const std::string& new_entry_name,
      bool has_transient_user_activation,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
      FileSystemAccessTransferTokenImpl* resolved_token);
  void PrepareForMove(
      storage::FileSystemURL destination_url,
      bool has_overwrite_permission,
      bool has_transient_user_activation,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)>
          callback);
  void DidTakeMoveLocks(
      storage::FileSystemURL destination_url,
      bool has_transient_user_activation,
      bool has_overwrite_permission,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
      std::vector<scoped_refptr<FileSystemAccessLockManager::LockHandle>>
          locks);
  template <typename CallbackArgType>
  void DidVerifySensitiveEntryAccess(
      base::OnceCallback<void(CallbackArgType)> callback,
      base::OnceCallback<void(CallbackArgType)> blocked_callback,
      CallbackArgType callback_arg,
      SensitiveEntryResult result);
  void VerifyDestinationSensitiveEntryAccessForMove(
      storage::FileSystemURL destination_url,
      bool has_overwrite_permission,
      bool has_transient_user_activation,
      std::vector<scoped_refptr<FileSystemAccessLockManager::LockHandle>> locks,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)>
          callback);
  void DidVerifySensitiveEntryAccessForMove(
      storage::FileSystemURL destination_url,
      bool has_overwrite_permission,
      bool has_transient_user_activation,
      std::vector<scoped_refptr<FileSystemAccessLockManager::LockHandle>> locks,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)>
          callback);
  // Invoked after confirming that the source entry at `url()` still exists and
  // matches `GetHandleType()` while holding exclusive move `locks`.
  void DidConfirmSourceExistsForMove(
      storage::FileSystemURL destination_url,
      bool has_overwrite_permission,
      bool has_transient_user_activation,
      std::vector<scoped_refptr<FileSystemAccessLockManager::LockHandle>> locks,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
      base::File::Error result);
  // Invoked with whether every entry under a moved directory is allowed at its
  // destination path. `allowed` is true when no descendant check applies, and
  // false when the entries cannot be listed.
  void DidVerifyMoveDescendants(
      storage::FileSystemURL destination_url,
      bool has_overwrite_permission,
      bool has_transient_user_activation,
      std::vector<scoped_refptr<FileSystemAccessLockManager::LockHandle>> locks,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
      bool allowed);
  // Only called if the move operation is not allowed to overwrite the target.
  void ConfirmMoveWillNotOverwriteDestination(
      const storage::FileSystemURL& destination_url,
      std::vector<scoped_refptr<FileSystemAccessLockManager::LockHandle>> locks,
      bool has_transient_user_activation,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
      base::File::Error result);
  void DoPerformMoveOperation(
      const storage::FileSystemURL& destination_url,
      std::vector<scoped_refptr<FileSystemAccessLockManager::LockHandle>> locks,
      bool has_transient_user_activation,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)>
          callback);

  void DidMove(
      storage::FileSystemURL destination_url,
      std::vector<scoped_refptr<FileSystemAccessLockManager::LockHandle>> locks,
      std::unique_ptr<FileSystemAccessSafeMoveHelper> move_helper,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
      blink::mojom::FileSystemAccessErrorPtr result);

  void OnGotRemoveEntryMetadata(
      const storage::FileSystemURL& url,
      bool recurse,
      scoped_refptr<FileSystemAccessLockManager::LockHandle> lock,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
      base::File::Error result,
      const base::File::Info& file_info);
  void PerformRemove(
      const storage::FileSystemURL& url,
      bool recurse,
      scoped_refptr<FileSystemAccessLockManager::LockHandle> lock,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)>
          callback);
  void DidRemove(
      const storage::FileSystemURL& url,
      bool recurse,
      scoped_refptr<FileSystemAccessLockManager::LockHandle> lock,
      base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr)> callback,
      base::File::Error result);

  bool ShouldTrackUsage(const storage::FileSystemURL& url) const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return url.type() != storage::kFileSystemTypeTemporary &&
           url.type() != storage::kFileSystemTypeTest;
  }

  PermissionStatus GetPermissionStatusForMode(
      blink::mojom::FileSystemAccessPermissionMode mode);

  // The FileSystemAccessManagerImpl that owns this instance.
  const raw_ptr<FileSystemAccessManagerImpl, DanglingUntriaged> manager_ =
      nullptr;
  base::WeakPtr<WebContents> web_contents_
      GUARDED_BY_CONTEXT(sequence_checker_);
  GlobalRenderFrameHostId outermost_main_frame_id_
      GUARDED_BY_CONTEXT(sequence_checker_);
  const BindingContext context_;
  storage::FileSystemURL url_ GUARDED_BY_CONTEXT(sequence_checker_);
  const SharedHandleState handle_state_;
};

template <typename CallbackArgType>
void FileSystemAccessHandleBase::RunWithPermission(
    blink::mojom::FileSystemAccessPermissionMode permission_to_request,
    base::OnceCallback<void(CallbackArgType)> callback,
    base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr,
                            CallbackArgType)> no_permission_callback,
    CallbackArgType callback_arg) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!base::FeatureList::IsEnabled(
          blink::features::kFileSystemAccessWriteMode)) {
    if (permission_to_request !=
        blink::mojom::FileSystemAccessPermissionMode::kReadWrite) {
      // Rejects invalid permission mode.
      mojo::ReportBadMessage("feature 'FileSystemAccessWriteMode' not enabled");
      std::move(no_permission_callback)
          .Run(file_system_access_error::FromStatus(
                   blink::mojom::FileSystemAccessStatus::kSecurityError),
               std::move(callback_arg));
      return;
    }
  }

  DoRequestPermission(
      permission_to_request,
      base::BindOnce(
          [](base::OnceCallback<void(CallbackArgType)> callback,
             base::OnceCallback<void(blink::mojom::FileSystemAccessErrorPtr,
                                     CallbackArgType)> no_permission_callback,
             CallbackArgType callback_arg,
             blink::mojom::FileSystemAccessErrorPtr result,
             blink::mojom::PermissionStatus status) {
            if (status == blink::mojom::PermissionStatus::GRANTED) {
              std::move(callback).Run(std::move(callback_arg));
              return;
            }
            if (result->status == blink::mojom::FileSystemAccessStatus::kOk) {
              result->status =
                  blink::mojom::FileSystemAccessStatus::kPermissionDenied;
            }
            std::move(no_permission_callback)
                .Run(std::move(result), std::move(callback_arg));
          },
          std::move(callback), std::move(no_permission_callback),
          std::move(callback_arg)));
}

template <typename CallbackArgType>
void FileSystemAccessHandleBase::RunWithSensitiveEntryAccess(
    const storage::FileSystemURL& url,
    const std::string& display_name,
    HandleType handle_type,
    AccessTrigger access_trigger,
    base::OnceCallback<void(CallbackArgType)> callback,
    base::OnceCallback<void(CallbackArgType)> blocked_callback,
    CallbackArgType callback_arg) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (!manager()->permission_context() ||
      url.type() == storage::FileSystemType::kFileSystemTypeTemporary) {
    // Skipping ConfirmSensitiveEntryAccess() as either of the following holds:
    // (1) no permission context. Possibly because manager() is being destroyed
    // or in a test.
    // (2) entry is in Bucket File System, i.e. not a real file or directory.
    std::move(callback).Run(std::move(callback_arg));
    return;
  }

  if (url.type() == storage::FileSystemType::kFileSystemTypeLocal &&
      !url.path().IsAbsolute()
#if BUILDFLAG(IS_ANDROID)
      && !url.path().IsContentUri()
#endif
  ) {
    // Local file system paths must be absolute (or Android content-URIs) to be
    // evaluated against the sensitive entry blocklist. Synthetic relative paths
    // (e.g. passed via `LaunchQueue`) are not valid local files and must be
    // blocked.
    callback.Reset();
    std::move(blocked_callback).Run(std::move(callback_arg));
    return;
  }

  PathType path_type =
      url.type() == storage::FileSystemType::kFileSystemTypeLocal
          ? PathType::kLocal
          : PathType::kExternal;
  const base::FilePath& path =
      path_type == PathType::kLocal ? url.path() : url.virtual_path();
  PathInfo path_info = display_name.empty()
                           ? PathInfo(path_type, path)
                           : PathInfo(path_type, path, display_name);
  // Wrap the callback so that if `permission_context()` is destroyed during
  // profile shutdown before `manager()` (and drops pending blocklist callbacks
  // while handle Mojo receivers are still connected), `blocked_callback` still
  // runs and responds to the Mojo callback.
  manager()->permission_context()->ConfirmSensitiveEntryAccess(
      context().storage_key.origin(), path_info, handle_type, access_trigger,
      context().frame_id,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          base::BindOnce(
              &FileSystemAccessHandleBase::DidVerifySensitiveEntryAccess<
                  CallbackArgType>,
              AsWeakPtr(), std::move(callback), std::move(blocked_callback),
              std::move(callback_arg)),
          SensitiveEntryResult::kAbort));
}

template <typename CallbackArgType>
void FileSystemAccessHandleBase::DidVerifySensitiveEntryAccess(
    base::OnceCallback<void(CallbackArgType)> callback,
    base::OnceCallback<void(CallbackArgType)> blocked_callback,
    CallbackArgType callback_arg,
    SensitiveEntryResult result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  switch (result) {
    case SensitiveEntryResult::kAllowed:
      std::move(callback).Run(std::move(callback_arg));
      break;
    case SensitiveEntryResult::kAbort:
      callback.Reset();
      std::move(blocked_callback).Run(std::move(callback_arg));
      break;
    case SensitiveEntryResult::kTryAgain:
      // `kTryAgain` indicates the user should pick a different entry in the
      // file picker dialog. It is only applicable to picker flows (e.g.
      // `ChooseEntries`) and should never occur for handle-based operations.
      NOTREACHED();
  }
}

}  // namespace content

#endif  // CONTENT_BROWSER_FILE_SYSTEM_ACCESS_FILE_SYSTEM_ACCESS_HANDLE_BASE_H_
