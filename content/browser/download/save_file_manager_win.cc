// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/download/save_file_manager_win.h"

#include <windows.h>
#include <winternl.h>

#include <aclapi.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/location.h"
#include "base/numerics/checked_math.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "base/win/scoped_handle.h"

namespace content {

namespace {

constexpr ULONG kFileOpenReparsePoint = 0x00200000;

using NtCreateFileFn = NTSTATUS(NTAPI*)(PHANDLE,
                                        ACCESS_MASK,
                                        POBJECT_ATTRIBUTES,
                                        PIO_STATUS_BLOCK,
                                        PLARGE_INTEGER,
                                        ULONG,
                                        ULONG,
                                        ULONG,
                                        ULONG,
                                        PVOID,
                                        ULONG);

using NtSetInformationFileFn =
    NTSTATUS(NTAPI*)(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG);

NtCreateFileFn GetNtCreateFile() {
  static const auto fn = reinterpret_cast<NtCreateFileFn>(
      ::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"), "NtCreateFile"));
  return fn;
}

NtSetInformationFileFn GetNtSetInformationFile() {
  static const auto fn =
      reinterpret_cast<NtSetInformationFileFn>(::GetProcAddress(
          ::GetModuleHandleW(L"ntdll.dll"), "NtSetInformationFile"));
  return fn;
}

bool IsValidSingleBasenameWin(const base::FilePath& basename) {
  const std::wstring& value = basename.value();
  return !value.empty() && value != L"." && value != L".." &&
         value.find(L'\\') == std::wstring::npos &&
         value.find(L'/') == std::wstring::npos &&
         value.find(L'\0') == std::wstring::npos;
}

bool IsSafeDiskHandleWin(HANDLE handle, bool expect_directory) {
  if (::GetFileType(handle) != FILE_TYPE_DISK) {
    return false;
  }
  FILE_ATTRIBUTE_TAG_INFO tag_info = {};
  if (!::GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &tag_info,
                                      sizeof(tag_info))) {
    const DWORD err = ::GetLastError();
    if (err != ERROR_INVALID_FUNCTION && err != ERROR_NOT_SUPPORTED &&
        err != ERROR_INVALID_PARAMETER) {
      return false;
    }
    // Some filesystems (e.g., WebDAV, SMB/NAS, VM shared folders) do not
    // support `FileAttributeTagInfo`; fall back to
    // `GetFileInformationByHandle()`.
    BY_HANDLE_FILE_INFORMATION file_info = {};
    if (!::GetFileInformationByHandle(handle, &file_info) ||
        (file_info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
      return false;
    }
    const bool is_dir =
        (file_info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    return is_dir == expect_directory;
  }
  const bool is_dir = (tag_info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
  if (is_dir != expect_directory) {
    return false;
  }
  if ((tag_info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
      IsReparseTagNameSurrogate(tag_info.ReparseTag)) {
    return false;
  }
  return true;
}

base::expected<base::win::ScopedHandle, NTSTATUS> OpenRelativeChildWin(
    HANDLE dir_handle,
    const std::wstring& child_name,
    ACCESS_MASK desired_access,
    ULONG share_access,
    ULONG create_disposition,
    ULONG create_options) {
  NtCreateFileFn nt_create_file = GetNtCreateFile();
  if (!nt_create_file) {
    return base::unexpected(
        static_cast<NTSTATUS>(0xC0000001));  // STATUS_UNSUCCESSFUL
  }

  USHORT byte_len = 0;
  USHORT max_len = 0;
  if (!base::CheckMul(child_name.size(), sizeof(wchar_t))
           .AssignIfValid(&byte_len) ||
      !base::CheckAdd(byte_len, sizeof(wchar_t)).AssignIfValid(&max_len)) {
    return base::unexpected(
        static_cast<NTSTATUS>(0xC000000D));  // STATUS_INVALID_PARAMETER
  }

  UNICODE_STRING relative_name = {};
  relative_name.Buffer = const_cast<wchar_t*>(child_name.c_str());
  relative_name.Length = byte_len;
  relative_name.MaximumLength = max_len;

  OBJECT_ATTRIBUTES obj_attr = {};
  InitializeObjectAttributes(&obj_attr, &relative_name, OBJ_CASE_INSENSITIVE,
                             dir_handle, nullptr);

  IO_STATUS_BLOCK io_status = {};
  HANDLE raw_handle = nullptr;
  const NTSTATUS status =
      nt_create_file(&raw_handle, desired_access, &obj_attr, &io_status,
                     nullptr, FILE_ATTRIBUTE_NORMAL, share_access,
                     create_disposition, create_options, nullptr, 0);
  if (NT_SUCCESS(status)) {
    return base::win::ScopedHandle(raw_handle);
  }
  return base::unexpected(status);
}

// Fail-closed check for whether `child_name` inside `dir_handle` is a
// directory, non-disk object, or name-surrogate / unverifiable reparse point.
bool IsUnsafeChildInDirWin(HANDLE dir_handle, const std::wstring& child_name) {
  static constexpr NTSTATUS kStatusObjectNameNotFound =
      static_cast<NTSTATUS>(0xC0000034);
  base::expected<base::win::ScopedHandle, NTSTATUS> existing =
      OpenRelativeChildWin(
          dir_handle, child_name, FILE_READ_ATTRIBUTES,
          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_OPEN,
          kFileOpenReparsePoint);
  if (!existing.has_value()) {
    return existing.error() != kStatusObjectNameNotFound;
  }
  if (!existing->is_valid()) {
    return true;
  }
  return !IsSafeDiskHandleWin(existing->get(), /*expect_directory=*/false);
}

NTSTATUS RenameHandleIntoDirWin(HANDLE source_handle,
                                HANDLE dest_dir_handle,
                                const std::wstring& to_basename) {
  static constexpr ULONG kFileRenameInformation = 10;
  NtSetInformationFileFn nt_set_information_file = GetNtSetInformationFile();
  if (!nt_set_information_file) {
    return static_cast<NTSTATUS>(0xC0000001);  // STATUS_UNSUCCESSFUL
  }
  size_t name_bytes = 0;
  size_t total_bytes = 0;
  if (!base::CheckMul(to_basename.size(), sizeof(wchar_t))
           .AssignIfValid(&name_bytes) ||
      !base::CheckAdd(sizeof(FILE_RENAME_INFO), name_bytes)
           .AssignIfValid(&total_bytes)) {
    return static_cast<NTSTATUS>(0xC000000D);  // STATUS_INVALID_PARAMETER
  }
  std::vector<uint8_t> buffer(total_bytes, 0);
  // SAFETY: `buffer` is sized to `sizeof(FILE_RENAME_INFO) + name_bytes` bytes
  // (zero-initialized), providing room for `FILE_RENAME_INFO` and its trailing
  // variable-length `FileName` array plus NUL terminator.
  auto* rename_info =
      UNSAFE_BUFFERS(reinterpret_cast<FILE_RENAME_INFO*>(buffer.data()));
  rename_info->ReplaceIfExists = TRUE;
  rename_info->RootDirectory = dest_dir_handle;
  rename_info->FileNameLength = base::checked_cast<DWORD>(name_bytes);
  // SAFETY: `rename_info->FileName` has `name_bytes` writable bytes allocated
  // at the tail of `buffer`, matching `to_basename.data()`'s byte length.
  UNSAFE_BUFFERS(
      std::memcpy(rename_info->FileName, to_basename.data(), name_bytes));
  IO_STATUS_BLOCK io_status = {};
  return nt_set_information_file(source_handle, &io_status, rename_info,
                                 base::checked_cast<ULONG>(buffer.size()),
                                 kFileRenameInformation);
}

// Opens `dir` with `FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | READ_CONTROL`,
// falling back without `READ_CONTROL` if denied (since `READ_CONTROL` is only
// needed for best-effort DACL inheritance checks).
base::win::ScopedHandle OpenDirWithOptionalReadControlWin(
    const base::FilePath& dir,
    DWORD share_mode,
    DWORD flags) {
  base::win::ScopedHandle handle(
      ::CreateFileW(dir.value().c_str(),
                    FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | READ_CONTROL,
                    share_mode, nullptr, OPEN_EXISTING, flags, nullptr));
  if (!handle.is_valid()) {
    const DWORD err = ::GetLastError();
    if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) {
      handle.Set(::CreateFileW(
          dir.value().c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
          share_mode, nullptr, OPEN_EXISTING, flags, nullptr));
    }
  }
  return handle;
}

bool DirectoryHasObjectInheritAceWin(HANDLE dir_handle) {
  PACL dacl = nullptr;
  PSECURITY_DESCRIPTOR sd = nullptr;
  if (::GetSecurityInfo(dir_handle, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                        nullptr, nullptr, &dacl, nullptr,
                        &sd) != ERROR_SUCCESS) {
    return false;
  }
  bool has_object_inherit = false;
  if (dacl) {
    ACL_SIZE_INFORMATION acl_info = {};
    if (::GetAclInformation(dacl, &acl_info, sizeof(acl_info),
                            AclSizeInformation)) {
      for (DWORD i = 0; i < acl_info.AceCount; ++i) {
        void* ace = nullptr;
        if (::GetAce(dacl, i, &ace) && ace) {
          auto* header = static_cast<ACE_HEADER*>(ace);
          if ((header->AceType == ACCESS_ALLOWED_ACE_TYPE ||
               header->AceType == ACCESS_ALLOWED_OBJECT_ACE_TYPE) &&
              (header->AceFlags & OBJECT_INHERIT_ACE) != 0) {
            has_object_inherit = true;
            break;
          }
        }
      }
    }
  }
  if (sd) {
    ::LocalFree(sd);
  }
  return has_object_inherit;
}

// Clears explicit ACEs and the protected-DACL flag on `handle` so the renamed
// file inherits the destination directory's ACL rather than retaining `%TEMP%`
// permissions. Only runs if `dest_dir_handle` has at least one inheritable file
// ACE so `SetSecurityInfo()` never writes a deny-all empty DACL.
void ResetFileDaclToInheritWin(HANDLE handle, HANDLE dest_dir_handle) {
  if (!DirectoryHasObjectInheritAceWin(dest_dir_handle)) {
    return;
  }
  ACL empty_dacl = {};
  if (::InitializeAcl(&empty_dacl, sizeof(empty_dacl), ACL_REVISION)) {
    ::SetSecurityInfo(
        handle, SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION | UNPROTECTED_DACL_SECURITY_INFORMATION,
        nullptr, nullptr, &empty_dacl, nullptr);
  }
}

void MarkHandleForDeletionWin(HANDLE handle) {
  FILE_DISPOSITION_INFO disposition = {.DeleteFile = TRUE};
  ::SetFileInformationByHandle(handle, FileDispositionInfo, &disposition,
                               sizeof(disposition));
}

bool CopyHandleContentsWin(HANDLE src_handle, HANDLE dst_handle) {
  static constexpr DWORD kBufferSize = 32768;
  std::vector<uint8_t> buffer(kBufferSize);
  for (;;) {
    DWORD bytes_read = 0;
    if (!::ReadFile(src_handle, buffer.data(), kBufferSize, &bytes_read,
                    nullptr)) {
      return false;
    }
    if (bytes_read == 0) {
      return true;
    }
    base::span<const uint8_t> remaining = base::span(buffer).first(bytes_read);
    while (!remaining.empty()) {
      DWORD bytes_written = 0;
      if (!::WriteFile(dst_handle, remaining.data(),
                       base::checked_cast<DWORD>(remaining.size()),
                       &bytes_written, nullptr) ||
          bytes_written == 0) {
        return false;
      }
      remaining = remaining.subspan(bytes_written);
    }
  }
}

bool IsUnsupportedAdsStatusWin(NTSTATUS status) {
  static constexpr NTSTATUS kStatusInvalidParameter =
      static_cast<NTSTATUS>(0xC000000D);
  static constexpr NTSTATUS kStatusInvalidDeviceRequest =
      static_cast<NTSTATUS>(0xC0000010);
  static constexpr NTSTATUS kStatusObjectNameInvalid =
      static_cast<NTSTATUS>(0xC0000033);
  static constexpr NTSTATUS kStatusNotSupported =
      static_cast<NTSTATUS>(0xC00000BB);
  return status == kStatusInvalidParameter ||
         status == kStatusInvalidDeviceRequest ||
         status == kStatusObjectNameInvalid || status == kStatusNotSupported;
}

bool VolumeSupportsNamedStreamsWin(HANDLE handle) {
  DWORD fs_flags = 0;
  if (!::GetVolumeInformationByHandleW(handle, nullptr, 0, nullptr, nullptr,
                                       &fs_flags, nullptr, 0)) {
    return true;
  }
  return (fs_flags & FILE_NAMED_STREAMS) != 0;
}

// Copies the `:Zone.Identifier` (Mark of the Web) Alternate Data Stream from
// `src_handle` to `dst_handle` using handle-relative NT opens if present.
// Returns false only if the source has a `:Zone.Identifier` stream that fails
// to copy to a destination volume that supports named streams.
bool CopyZoneIdentifierStreamWin(HANDLE src_handle, HANDLE dst_handle) {
  static constexpr NTSTATUS kStatusObjectNameNotFound =
      static_cast<NTSTATUS>(0xC0000034);
  if (!VolumeSupportsNamedStreamsWin(src_handle) ||
      !VolumeSupportsNamedStreamsWin(dst_handle)) {
    return true;
  }
  base::expected<base::win::ScopedHandle, NTSTATUS> src_zone =
      OpenRelativeChildWin(
          src_handle, L":Zone.Identifier", FILE_READ_DATA | SYNCHRONIZE,
          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_OPEN,
          FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT);
  if (!src_zone.has_value()) {
    return src_zone.error() == kStatusObjectNameNotFound ||
           IsUnsupportedAdsStatusWin(src_zone.error());
  }
  if (!src_zone->is_valid()) {
    return false;
  }
  base::expected<base::win::ScopedHandle, NTSTATUS> dst_zone =
      OpenRelativeChildWin(
          dst_handle, L":Zone.Identifier", FILE_WRITE_DATA | SYNCHRONIZE,
          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
          FILE_OVERWRITE_IF,
          FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT);
  if (!dst_zone.has_value()) {
    return IsUnsupportedAdsStatusWin(dst_zone.error());
  }
  if (!dst_zone->is_valid()) {
    return false;
  }
  return CopyHandleContentsWin(src_zone->get(), dst_zone->get());
}

bool CopyAndRenameCrossVolumeInDirWin(HANDLE source_handle,
                                      HANDLE dest_dir_handle,
                                      const std::wstring& to_basename) {
  static constexpr NTSTATUS kStatusObjectNameCollision =
      static_cast<NTSTATUS>(0xC0000035);
  base::win::ScopedHandle temp_handle;
  for (int attempt = 0; attempt < 10; ++attempt) {
    const std::wstring temp_name =
        L".crdownload_tmp_" +
        base::UTF8ToWide(base::UnguessableToken::Create().ToString());
    base::expected<base::win::ScopedHandle, NTSTATUS> opened_temp =
        OpenRelativeChildWin(
            dest_dir_handle, temp_name,
            FILE_WRITE_DATA | DELETE | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_CREATE,
            FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT |
                kFileOpenReparsePoint);
    if (opened_temp.has_value()) {
      temp_handle = std::move(opened_temp).value();
      break;
    }
    if (opened_temp.error() != kStatusObjectNameCollision) {
      return false;
    }
  }
  if (!temp_handle.is_valid()) {
    return false;
  }

  if (!CopyHandleContentsWin(source_handle, temp_handle.get()) ||
      !CopyZoneIdentifierStreamWin(source_handle, temp_handle.get())) {
    MarkHandleForDeletionWin(temp_handle.get());
    return false;
  }

  // Re-check right before atomic rename to narrow any TOCTOU window.
  if (IsUnsafeChildInDirWin(dest_dir_handle, to_basename)) {
    MarkHandleForDeletionWin(temp_handle.get());
    return false;
  }

  if (!NT_SUCCESS(RenameHandleIntoDirWin(temp_handle.get(), dest_dir_handle,
                                         to_basename))) {
    MarkHandleForDeletionWin(temp_handle.get());
    return false;
  }

  MarkHandleForDeletionWin(source_handle);
  return true;
}

}  // namespace

base::expected<base::win::ScopedHandle, WinPinDirectoryError>
TryPinSaveResourceDirectoryWin(const base::FilePath& dir) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  // Request `FILE_LIST_DIRECTORY` (in addition to `FILE_READ_ATTRIBUTES`) so
  // Windows NT `IoSetShareAccess` enforces the `FILE_SHARE_DELETE` exclusion
  // and prevents the leaf directory from being renamed or deleted while pinned.
  base::win::ScopedHandle handle = OpenDirWithOptionalReadControlWin(
      dir, FILE_SHARE_READ | FILE_SHARE_WRITE,
      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT);
  if (!handle.is_valid()) {
    const DWORD err = ::GetLastError();
    return base::unexpected(
        (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
            ? WinPinDirectoryError::kNotFound
            : WinPinDirectoryError::kFailed);
  }
  if (!IsSafeDiskHandleWin(handle.get(), /*expect_directory=*/true)) {
    return base::unexpected(WinPinDirectoryError::kFailed);
  }
  return handle;
}

bool IsUnsafeSaveDestinationWin(const base::FilePath& path) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  const base::FilePath stripped =
      path.EndsWithSeparator() ? path.StripTrailingSeparators() : path;
  const DWORD attrs = ::GetFileAttributesW(stripped.value().c_str());
  if (attrs == INVALID_FILE_ATTRIBUTES) {
    const DWORD err = ::GetLastError();
    return err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND;
  }
  if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) == 0) {
    return false;
  }

  base::win::ScopedHandle handle(::CreateFileW(
      stripped.value().c_str(), FILE_READ_ATTRIBUTES,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
      nullptr));
  if (!handle.is_valid()) {
    // Fail closed: `FILE_ATTRIBUTE_REPARSE_POINT` is set, and we could not
    // verify that it is a benign non-surrogate placeholder.
    return true;
  }
  if (::GetFileType(handle.get()) != FILE_TYPE_DISK) {
    return true;
  }

  FILE_ATTRIBUTE_TAG_INFO tag_info = {};
  if (!::GetFileInformationByHandleEx(handle.get(), FileAttributeTagInfo,
                                      &tag_info, sizeof(tag_info))) {
    return true;
  }
  return IsReparseTagNameSurrogate(tag_info.ReparseTag);
}

bool ReplaceSaveFileInDirWin(const base::FilePath& staged_path,
                             HANDLE dest_dir_handle,
                             const base::FilePath& to_basename) {
  static constexpr NTSTATUS kStatusNotSameDevice =
      static_cast<NTSTATUS>(0xC00000D4);
  if (dest_dir_handle == nullptr || dest_dir_handle == INVALID_HANDLE_VALUE ||
      staged_path.ReferencesParent() || staged_path.EndsWithSeparator() ||
      !IsValidSingleBasenameWin(to_basename)) {
    return false;
  }
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);

  // Open and validate the closed staged source file with
  // `FILE_FLAG_OPEN_REPARSE_POINT` so a swapped symlink in `%TEMP%` is never
  // moved or copied. Request `WRITE_DAC` so a same-volume rename can reset the
  // file's DACL to inherit from the destination directory (falling back without
  // `WRITE_DAC` if denied).
  bool has_write_dac = true;
  base::win::ScopedHandle source_handle(::CreateFileW(
      staged_path.value().c_str(),
      DELETE | FILE_READ_DATA | FILE_READ_ATTRIBUTES | WRITE_DAC,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
      OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
  if (!source_handle.is_valid()) {
    has_write_dac = false;
    source_handle.Set(::CreateFileW(
        staged_path.value().c_str(),
        DELETE | FILE_READ_DATA | FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
  }
  if (!source_handle.is_valid() ||
      !IsSafeDiskHandleWin(source_handle.get(), /*expect_directory=*/false)) {
    return false;
  }

  if (IsUnsafeChildInDirWin(dest_dir_handle, to_basename.value())) {
    return false;
  }

  const NTSTATUS rename_status = RenameHandleIntoDirWin(
      source_handle.get(), dest_dir_handle, to_basename.value());
  if (NT_SUCCESS(rename_status)) {
    if (has_write_dac) {
      ResetFileDaclToInheritWin(source_handle.get(), dest_dir_handle);
    }
    return true;
  }

  if (rename_status == kStatusNotSameDevice) {
    return CopyAndRenameCrossVolumeInDirWin(
        source_handle.get(), dest_dir_handle, to_basename.value());
  }
  return false;
}

bool ReplaceSaveFileWin(const base::FilePath& staged_path,
                        const base::FilePath& final_name) {
  if (final_name.ReferencesParent() || final_name.EndsWithSeparator()) {
    return false;
  }
  const base::FilePath parent_dir = final_name.DirName();
  if (!base::CreateDirectory(parent_dir)) {
    return false;
  }
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  // Omit `FILE_FLAG_OPEN_REPARSE_POINT` when opening the user-chosen save
  // directory so relocated folders (e.g., an NTFS junction or mounted volume at
  // `Downloads`) remain supported, matching POSIX `OpenParentDir()`.
  base::win::ScopedHandle parent_handle = OpenDirWithOptionalReadControlWin(
      parent_dir, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
      FILE_FLAG_BACKUP_SEMANTICS);
  if (!parent_handle.is_valid() ||
      ::GetFileType(parent_handle.get()) != FILE_TYPE_DISK) {
    return false;
  }
  BY_HANDLE_FILE_INFORMATION parent_info = {};
  if (!::GetFileInformationByHandle(parent_handle.get(), &parent_info) ||
      (parent_info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
    return false;
  }
  return ReplaceSaveFileInDirWin(staged_path, parent_handle.get(),
                                 final_name.BaseName());
}

void DeleteSaveFileInDirNoFollowWin(HANDLE dir_handle,
                                    const base::FilePath& basename) {
  if (dir_handle == nullptr || dir_handle == INVALID_HANDLE_VALUE ||
      !IsValidSingleBasenameWin(basename)) {
    return;
  }
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  base::expected<base::win::ScopedHandle, NTSTATUS> handle =
      OpenRelativeChildWin(
          dir_handle, basename.value(), DELETE | FILE_READ_ATTRIBUTES,
          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_OPEN,
          kFileOpenReparsePoint);
  if (!handle.has_value() || !handle->is_valid() ||
      !IsSafeDiskHandleWin(handle->get(), /*expect_directory=*/false)) {
    return;
  }
  MarkHandleForDeletionWin(handle->get());
}

}  // namespace content
