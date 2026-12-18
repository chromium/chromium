// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/win/file_security_util.h"

#include <windows.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/strings/string_util.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/types/expected.h"
#include "base/win/access_control_list.h"
#include "base/win/access_token.h"
#include "base/win/scoped_handle.h"
#include "base/win/security_descriptor.h"
#include "base/win/sid.h"

namespace remoting {

namespace {

constexpr wchar_t kTrustedInstallerSidString[] =
    L"S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464";

// `SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION` ensures that if an open
// ever lands on a named pipe, the server only gets an identification-level
// token for this (privileged) caller and cannot impersonate it.
// `SECURITY_SQOS_PRESENT` shares its value with `FILE_FLAG_OPEN_NO_RECALL`,
// which only prevents recalling offline (remote storage) file data; it does not
// affect metadata, security descriptor, or delete operations, and
// `ReadVerifiedConfigFile()` rejects cloud/offline placeholder files as reparse
// points before reading.
constexpr DWORD kOpenNoFollowFlags =
    FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS |
    SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION;

// Owner, group, and protected DACL, as written by
// `WriteNonPropagatingSecurityDescriptor()`.
constexpr SECURITY_INFORMATION kNonPropagatingSdInfo =
    OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION |
    DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION;

constexpr std::wstring_view kExtendedPrefix = L"\\\\?\\";
constexpr std::wstring_view kExtendedUncPrefix = L"\\\\?\\UNC\\";
constexpr std::wstring_view kUncPrefix = L"\\\\";

// Enables `SeBackupPrivilege` and `SeRestorePrivilege` on a thread-scoped
// impersonation copy of the process token (`ImpersonateSelf`) for the lifetime
// of this object, and reverts to the process token on destruction. The process
// token is never modified, so other threads never observe these privileges.
// With both privileges enabled, `CreateFileW` with `FILE_FLAG_BACKUP_SEMANTICS`
// is granted the requested rights (plus the `SYNCHRONIZE |
// FILE_READ_ATTRIBUTES` that `CreateFileW` always adds) even if the DACL
// explicitly denies `BA`. Elevated administrators and `LocalSystem` both hold
// these privileges.
class ScopedBackupRestorePrivileges {
 public:
  ScopedBackupRestorePrivileges() {
    if (base::win::AccessToken::FromCurrentThread().has_value()) {
      LOG(ERROR) << "Thread is already impersonating; not enabling "
                 << "backup/restore privileges";
      return;
    }
    // `FromCurrentThread()` returns nullopt for any `OpenThreadToken` failure.
    // Only `ERROR_NO_TOKEN` means the thread is not impersonating; otherwise
    // `ImpersonateSelf()` would replace the caller's impersonation and
    // `Revert()` would then drop it.
    const DWORD thread_token_error = ::GetLastError();
    if (thread_token_error != ERROR_NO_TOKEN) {
      LOG(ERROR) << "Failed to query the thread token; not enabling "
                 << "backup/restore privileges: "
                 << logging::SystemErrorCodeToString(thread_token_error);
      return;
    }
    if (!::ImpersonateSelf(SecurityImpersonation)) {
      PLOG(ERROR) << "ImpersonateSelf failed";
      return;
    }
    impersonating_ = true;

    std::optional<base::win::AccessToken> token =
        base::win::AccessToken::FromCurrentThread(
            /*open_as_self=*/true, TOKEN_ADJUST_PRIVILEGES);
    if (!token.has_value()) {
      PLOG(ERROR) << "Failed to open the impersonation token";
      Revert();
      return;
    }
    // `SetPrivilege()` can fail without a Win32 error (e.g. when the privilege
    // is not held), so this does not use `PLOG`.
    if (!token->SetPrivilege(SE_BACKUP_NAME, /*enable=*/true).has_value() ||
        !token->SetPrivilege(SE_RESTORE_NAME, /*enable=*/true).has_value()) {
      LOG(ERROR) << "Failed to enable backup/restore privileges";
      Revert();
      return;
    }
    enabled_ = true;
  }

  ScopedBackupRestorePrivileges(const ScopedBackupRestorePrivileges&) = delete;
  ScopedBackupRestorePrivileges& operator=(
      const ScopedBackupRestorePrivileges&) = delete;

  ~ScopedBackupRestorePrivileges() { Revert(); }

  bool enabled() const { return enabled_; }

 private:
  void Revert() {
    if (impersonating_) {
      // Failing to revert would leave this thread running with backup/restore
      // privileges enabled.
      PCHECK(::RevertToSelf());
      impersonating_ = false;
    }
  }

  bool impersonating_ = false;
  bool enabled_ = false;
};

HANDLE CreateFileNoFollow(const base::FilePath& path,
                          DWORD desired_access,
                          DWORD share_mode) {
  return ::CreateFileW(path.value().c_str(), desired_access, share_mode,
                       /*lpSecurityAttributes=*/nullptr, OPEN_EXISTING,
                       kOpenNoFollowFlags, /*hTemplateFile=*/nullptr);
}

// Returns true if any `\`-separated component of `path` is `.` or `..`.
bool HasDotComponent(std::wstring_view path) {
  size_t start = 0;
  while (true) {
    const size_t end = path.find(L'\\', start);
    const std::wstring_view component = end == std::wstring_view::npos
                                            ? path.substr(start)
                                            : path.substr(start, end - start);
    if (component == L"." || component == L"..") {
      return true;
    }
    if (end == std::wstring_view::npos) {
      return false;
    }
    start = end + 1;
  }
}

// Returns true if `rest` (an extended-length path with the `\\?\` prefix
// removed) starts with `X:\`, `UNC\server\`, or `Volume{GUID}\`.
bool IsAllowedExtendedLengthRoot(std::wstring_view rest) {
  if (rest.size() >= 3 && base::IsAsciiAlpha(rest[0]) && rest[1] == L':' &&
      rest[2] == L'\\') {
    return true;
  }

  constexpr std::wstring_view kUnc = L"UNC\\";
  if (base::StartsWith(rest, kUnc, base::CompareCase::INSENSITIVE_ASCII)) {
    // Require a non-empty server name followed by a separator.
    const size_t separator = rest.find(L'\\', kUnc.size());
    return separator != std::wstring_view::npos && separator > kUnc.size();
  }

  // `Volume{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}\`.
  constexpr std::wstring_view kVolume = L"Volume{";
  constexpr size_t kGuidLength = 36;
  if (!base::StartsWith(rest, kVolume, base::CompareCase::INSENSITIVE_ASCII) ||
      rest.size() < kVolume.size() + kGuidLength + 2) {
    return false;
  }
  const std::wstring_view guid = rest.substr(kVolume.size(), kGuidLength);
  for (size_t i = 0; i < guid.size(); ++i) {
    const bool is_dash_position = i == 8 || i == 13 || i == 18 || i == 23;
    if (is_dash_position ? guid[i] != L'-' : !base::IsHexDigit(guid[i])) {
      return false;
    }
  }
  return rest[kVolume.size() + kGuidLength] == L'}' &&
         rest[kVolume.size() + kGuidLength + 1] == L'\\';
}

// Returns the character length of the root prefix (including its trailing `\`)
// of a validated extended-length path (`\\?\X:\`, `\\?\UNC\server\share\`, or
// `\\?\Volume{GUID}\`), or 0 if `ext` does not have a valid root.
size_t GetExtendedRootLength(std::wstring_view ext) {
  if (!ext.starts_with(kExtendedPrefix)) {
    return 0;
  }
  const std::wstring_view rest = ext.substr(kExtendedPrefix.size());
  if (rest.size() >= 3 && base::IsAsciiAlpha(rest[0]) && rest[1] == L':' &&
      rest[2] == L'\\') {
    return kExtendedPrefix.size() + 3;
  }
  constexpr std::wstring_view kUnc = L"UNC\\";
  if (base::StartsWith(rest, kUnc, base::CompareCase::INSENSITIVE_ASCII)) {
    const size_t server_end = rest.find(L'\\', kUnc.size());
    if (server_end == std::wstring_view::npos || server_end == kUnc.size()) {
      return 0;
    }
    const size_t share_end = rest.find(L'\\', server_end + 1);
    if (share_end == std::wstring_view::npos) {
      return rest.size() > server_end + 1 ? ext.size() : 0;
    }
    return share_end > server_end + 1 ? kExtendedPrefix.size() + share_end + 1
                                      : 0;
  }
  constexpr std::wstring_view kVolume = L"Volume{";
  constexpr size_t kGuidLength = 36;
  if (base::StartsWith(rest, kVolume, base::CompareCase::INSENSITIVE_ASCII) &&
      rest.size() >= kVolume.size() + kGuidLength + 2 &&
      rest[kVolume.size() + kGuidLength] == L'}' &&
      rest[kVolume.size() + kGuidLength + 1] == L'\\') {
    return kExtendedPrefix.size() + kVolume.size() + kGuidLength + 2;
  }
  return 0;
}

// Trims trailing backslashes from an extended-length path without stripping
// the trailing backslash of its root (`\\?\X:\` or `\\?\Volume{GUID}\`).
std::wstring TrimExtendedTrailingSeparators(std::wstring_view ext) {
  const size_t root_len = GetExtendedRootLength(ext);
  while (ext.size() > root_len && ext.ends_with(L'\\')) {
    ext.remove_suffix(1);
  }
  return std::wstring(ext);
}

// Converts a validated extended-length path to `GetCanonicalPath()` form
// (`X:\...`, `\\server\...`, or `\\?\Volume{GUID}\...`).
base::FilePath ExtendedToCanonicalForm(std::wstring_view ext) {
  if (base::StartsWith(ext, kExtendedUncPrefix,
                       base::CompareCase::INSENSITIVE_ASCII)) {
    return base::FilePath(std::wstring(kUncPrefix) +
                          std::wstring(ext.substr(kExtendedUncPrefix.size())));
  }
  constexpr std::wstring_view kExtendedVolumePrefix = L"\\\\?\\Volume{";
  if (base::StartsWith(ext, kExtendedVolumePrefix,
                       base::CompareCase::INSENSITIVE_ASCII)) {
    return base::FilePath(ext);
  }
  if (ext.starts_with(kExtendedPrefix)) {
    return base::FilePath(ext.substr(kExtendedPrefix.size()));
  }
  return base::FilePath(ext);
}

// Validates that an already extended-length path string (`\\?\...`) has a valid
// root and no empty components, `.` / `..` components, or alternate-data-stream
// colons (`:`) below its root. Returns the trimmed extended-length string on
// success.
std::optional<std::wstring> ValidateExtendedPathString(std::wstring_view ext) {
  std::wstring trimmed = TrimExtendedTrailingSeparators(ext);
  const size_t root_len = GetExtendedRootLength(trimmed);
  if (root_len == 0) {
    return std::nullopt;
  }
  const std::wstring_view remainder =
      std::wstring_view(trimmed).substr(root_len);
  if (remainder.empty()) {
    return trimmed;
  }
  size_t start = 0;
  while (true) {
    const size_t end = remainder.find(L'\\', start);
    const std::wstring_view component =
        end == std::wstring_view::npos ? remainder.substr(start)
                                       : remainder.substr(start, end - start);
    if (component.empty() || component == L"." || component == L".." ||
        component.find(L':') != std::wstring_view::npos) {
      return std::nullopt;
    }
    if (end == std::wstring_view::npos) {
      break;
    }
    start = end + 1;
  }
  return trimmed;
}

// Validates that `path` converts to extended-length form and has no empty
// components, `.` / `..` components, or alternate-data-stream colons (`:`)
// below its root. Returns the trimmed extended-length string on success.
std::optional<std::wstring> ValidateExtendedPathComponents(
    const base::FilePath& path) {
  const std::optional<base::FilePath> ext = ToExtendedLengthPath(path);
  if (!ext.has_value()) {
    return std::nullopt;
  }
  return ValidateExtendedPathString(ext->value());
}

// Splits the validated path remainder strictly below an extended root prefix
// into non-empty components.
std::vector<base::FilePath::StringType> SplitValidatedRemainder(
    std::wstring_view remainder) {
  std::vector<base::FilePath::StringType> components;
  if (remainder.empty()) {
    return components;
  }
  size_t start = 0;
  while (true) {
    const size_t end = remainder.find(L'\\', start);
    const std::wstring_view comp = end == std::wstring_view::npos
                                       ? remainder.substr(start)
                                       : remainder.substr(start, end - start);
    components.emplace_back(comp);
    if (end == std::wstring_view::npos) {
      break;
    }
    start = end + 1;
  }
  return components;
}

// Extracts path components of validated extended-length `ext_candidate`
// strictly below validated extended-length `ext_root` via lexical
// case-insensitive comparison without performing filesystem I/O.
std::optional<std::vector<base::FilePath::StringType>>
ExtractRelativeComponentsLexical(std::wstring_view ext_root,
                                 std::wstring_view ext_candidate) {
  if (ext_candidate.size() <= ext_root.size()) {
    return std::nullopt;
  }
  if (!base::FilePath::CompareEqualIgnoreCase(
          ext_candidate.substr(0, ext_root.size()), ext_root)) {
    return std::nullopt;
  }

  std::wstring_view suffix;
  if (ext_root.ends_with(L'\\')) {
    suffix = ext_candidate.substr(ext_root.size());
  } else {
    if (ext_candidate[ext_root.size()] != L'\\') {
      return std::nullopt;
    }
    suffix = ext_candidate.substr(ext_root.size() + 1);
  }
  if (suffix.empty()) {
    return std::nullopt;
  }
  return SplitValidatedRemainder(suffix);
}

// Extracts path components of validated extended-length `ext_candidate`
// strictly below validated extended-length `ext_root`. Falls back to 8.3
// long-path expansion only when both paths share the same extended root prefix
// (avoiding outbound SMB/NTLM probing or cross-volume filesystem access) and
// expands `ext_candidate` only to `ext_root`'s component depth so non-existent
// descendants still match.
std::optional<std::vector<base::FilePath::StringType>>
ExtractRelativeComponents(std::wstring_view ext_root,
                          std::wstring_view ext_candidate) {
  if (std::optional<std::vector<base::FilePath::StringType>> lexical =
          ExtractRelativeComponentsLexical(ext_root, ext_candidate);
      lexical.has_value()) {
    return lexical;
  }

  const size_t root_prefix_len = GetExtendedRootLength(ext_root);
  const size_t cand_prefix_len = GetExtendedRootLength(ext_candidate);
  if (root_prefix_len == 0 || root_prefix_len != cand_prefix_len ||
      !base::FilePath::CompareEqualIgnoreCase(
          ext_root.substr(0, root_prefix_len),
          ext_candidate.substr(0, cand_prefix_len))) {
    return std::nullopt;
  }

  // If `ext_root` is itself a root (zero components below the root prefix),
  // any descendant on the same root would already have matched lexically.
  if (root_prefix_len == ext_root.size()) {
    return std::nullopt;
  }

  const std::vector<base::FilePath::StringType> root_components =
      SplitValidatedRemainder(ext_root.substr(root_prefix_len));
  const std::vector<base::FilePath::StringType> cand_components =
      SplitValidatedRemainder(ext_candidate.substr(cand_prefix_len));
  if (cand_components.size() <= root_components.size()) {
    return std::nullopt;
  }

  // Expand only the prefix of `ext_candidate` matching `ext_root`'s component
  // depth so `MakeLongFilePath()` does not probe deeper components and still
  // succeeds when the descendant tail does not exist yet.
  std::wstring cand_prefix(ext_candidate.substr(0, cand_prefix_len));
  for (size_t i = 0; i < root_components.size(); ++i) {
    if (i > 0) {
      cand_prefix.push_back(L'\\');
    }
    cand_prefix.append(cand_components[i]);
  }

  const base::FilePath long_root =
      base::MakeLongFilePath(base::FilePath(ext_root));
  const base::FilePath long_cand_prefix =
      base::MakeLongFilePath(base::FilePath(cand_prefix));
  if (long_root.empty() || long_cand_prefix.empty()) {
    return std::nullopt;
  }
  const std::optional<std::wstring> validated_long_root =
      ValidateExtendedPathComponents(long_root);
  const std::optional<std::wstring> validated_long_cand =
      ValidateExtendedPathComponents(long_cand_prefix);
  if (!validated_long_root.has_value() || !validated_long_cand.has_value() ||
      !base::FilePath::CompareEqualIgnoreCase(*validated_long_root,
                                              *validated_long_cand)) {
    return std::nullopt;
  }

  return std::vector<base::FilePath::StringType>(
      cand_components.begin() + root_components.size(), cand_components.end());
}

// Returns the local volume root (`X:\` or `\\?\Volume{GUID}\`) of `path`, or
// `std::nullopt` for UNC/network or invalid paths.
std::optional<base::FilePath> GetLocalVolumeRoot(const base::FilePath& path) {
  const std::optional<std::wstring> ext = ValidateExtendedPathComponents(path);
  if (!ext.has_value() ||
      base::StartsWith(*ext, kExtendedUncPrefix,
                       base::CompareCase::INSENSITIVE_ASCII)) {
    return std::nullopt;
  }
  const size_t root_len = GetExtendedRootLength(*ext);
  if (root_len == 0) {
    return std::nullopt;
  }
  return ExtendedToCanonicalForm(std::wstring_view(*ext).substr(0, root_len));
}

bool IsTransientSharingError(DWORD err) {
  return err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION;
}

ReadConfigFileError MapOpenError(DWORD err) {
  if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
    return ReadConfigFileError::kNotFound;
  }
  if (IsTransientSharingError(err)) {
    return ReadConfigFileError::kTransientError;
  }
  if (err == ERROR_ACCESS_DENIED || err == ERROR_INVALID_NAME ||
      err == ERROR_BAD_FILE_TYPE) {
    return ReadConfigFileError::kSecurityViolation;
  }
  return ReadConfigFileError::kIoError;
}

struct ResolvedDirectoryChain {
  base::FilePath canonical_root;
  std::vector<base::FilePath::StringType> components;
};

// Opens an already-validated extended-length `ext_root` path without
// `FILE_FLAG_OPEN_REPARSE_POINT` (so legitimate system-level `%ProgramData%`
// symlinks or folder-mounted volumes are allowed), enforces SQOS
// identification, `FILE_TYPE_DISK`, and `FILE_ATTRIBUTE_DIRECTORY`, and
// returns its canonical path.
base::expected<base::FilePath, ReadConfigFileError>
OpenTrustedRootAndGetCanonicalPath(const std::wstring& ext_root,
                                   bool log_errors) {
  constexpr DWORD kShareAll =
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
  base::win::ScopedHandle root_handle(::CreateFileW(
      ext_root.c_str(), FILE_READ_ATTRIBUTES, kShareAll, nullptr, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS | SECURITY_SQOS_PRESENT |
          SECURITY_IDENTIFICATION,
      nullptr));
  if (!root_handle.is_valid()) {
    const DWORD err = ::GetLastError();
    if (log_errors) {
      LOG(ERROR) << "Failed to open trusted root " << ext_root << ": "
                 << logging::SystemErrorCodeToString(err);
    }
    return base::unexpected(MapOpenError(err));
  }
  if (::GetFileType(root_handle.Get()) != FILE_TYPE_DISK) {
    if (log_errors) {
      LOG(ERROR) << "Trusted root is not a disk directory: " << ext_root;
    }
    return base::unexpected(ReadConfigFileError::kSecurityViolation);
  }
  BY_HANDLE_FILE_INFORMATION info = {};
  if (!::GetFileInformationByHandle(root_handle.Get(), &info)) {
    const DWORD err = ::GetLastError();
    if (log_errors) {
      LOG(ERROR) << "GetFileInformationByHandle failed for trusted root "
                 << ext_root << ": " << logging::SystemErrorCodeToString(err);
    }
    return base::unexpected(ReadConfigFileError::kIoError);
  }
  if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
    if (log_errors) {
      LOG(ERROR) << "Trusted root is not a directory: " << ext_root;
    }
    return base::unexpected(ReadConfigFileError::kSecurityViolation);
  }
  std::optional<base::FilePath> canonical_root =
      GetCanonicalPath(root_handle.Get());
  if (!canonical_root.has_value()) {
    return base::unexpected(ReadConfigFileError::kIoError);
  }
  return std::move(*canonical_root);
}

// Opens `trusted_root` (without `FILE_FLAG_OPEN_REPARSE_POINT` so legitimate
// system-level `%ProgramData%` symlinks or folder-mounted volumes are allowed)
// to resolve its canonical path, and extracts the relative components of
// `target_dir` strictly below it.
base::expected<ResolvedDirectoryChain, ReadConfigFileError>
ResolveTrustedRootAndComponents(const base::FilePath& trusted_root,
                                const base::FilePath& target_dir) {
  const std::optional<std::wstring> ext_root =
      ValidateExtendedPathComponents(trusted_root);
  const std::optional<std::wstring> ext_target =
      ValidateExtendedPathComponents(target_dir);
  if (!ext_root.has_value() || !ext_target.has_value()) {
    LOG(ERROR) << "Invalid trusted root or target directory path: "
               << target_dir.value();
    return base::unexpected(ReadConfigFileError::kSecurityViolation);
  }

  base::expected<base::FilePath, ReadConfigFileError> canonical_root =
      OpenTrustedRootAndGetCanonicalPath(*ext_root, /*log_errors=*/true);
  if (!canonical_root.has_value()) {
    return base::unexpected(canonical_root.error());
  }

  std::optional<std::vector<base::FilePath::StringType>> components =
      ExtractRelativeComponents(*ext_root, *ext_target);
  if (!components.has_value()) {
    const std::optional<std::wstring> ext_canonical_root =
        ValidateExtendedPathComponents(*canonical_root);
    if (ext_canonical_root.has_value()) {
      components = ExtractRelativeComponents(*ext_canonical_root, *ext_target);
    }
  }
  if (!components.has_value()) {
    LOG(ERROR) << "Directory " << target_dir.value() << " is not below "
               << trusted_root.value();
    return base::unexpected(ReadConfigFileError::kSecurityViolation);
  }

  return ResolvedDirectoryChain{
      .canonical_root = std::move(*canonical_root),
      .components = std::move(*components),
  };
}

bool MatchesExpectedCanonicalPath(const base::FilePath& actual_canonical,
                                  const base::FilePath& expected_canonical) {
  // The comparison is case-insensitive and does not account for directories
  // with per-directory case sensitivity enabled (`FILE_CS_FLAG_CASE_SENSITIVE_
  // DIR`). This can only cause a false match between two names differing by
  // case inside such a directory, which requires write access to the parent;
  // callers verify admin-owned parents, so that is not a concern here.
  if (base::FilePath::CompareEqualIgnoreCase(actual_canonical.value(),
                                             expected_canonical.value())) {
    return true;
  }

  // Expand any 8.3 short component in `expected_canonical` (without resolving
  // junctions or symlinks) in case a caller passed a short name below the
  // canonical root.
  const base::FilePath expanded = base::MakeLongFilePath(expected_canonical);
  if (!expanded.empty() && base::FilePath::CompareEqualIgnoreCase(
                               actual_canonical.value(), expanded.value())) {
    return true;
  }

  LOG(ERROR) << "Canonical path mismatch. Expected: "
             << expected_canonical.value()
             << ", Actual: " << actual_canonical.value();
  return false;
}

}  // namespace

PinnedDirectoryChain::PinnedDirectoryChain() = default;
PinnedDirectoryChain::PinnedDirectoryChain(PinnedDirectoryChain&&) noexcept =
    default;
PinnedDirectoryChain& PinnedDirectoryChain::operator=(
    PinnedDirectoryChain&&) noexcept = default;
PinnedDirectoryChain::~PinnedDirectoryChain() = default;

bool SameFileObject(const BY_HANDLE_FILE_INFORMATION& a,
                    const BY_HANDLE_FILE_INFORMATION& b) {
  return a.dwVolumeSerialNumber == b.dwVolumeSerialNumber &&
         a.nFileIndexHigh == b.nFileIndexHigh &&
         a.nFileIndexLow == b.nFileIndexLow;
}

std::optional<base::FilePath> ToExtendedLengthPath(const base::FilePath& path) {
  const base::FilePath normalized = path.NormalizePathSeparators();
  const std::wstring& value = normalized.value();
  // This also rejects `\\.\` device paths, which have a `.` component. Other
  // components made of dots or spaces (e.g. `...`) are literal names in
  // extended-length form, so they are allowed.
  if (HasDotComponent(value)) {
    return std::nullopt;
  }
  if (value.starts_with(kExtendedPrefix)) {
    if (!IsAllowedExtendedLengthRoot(
            std::wstring_view(value).substr(kExtendedPrefix.size()))) {
      return std::nullopt;
    }
    return normalized;
  }
  if (!normalized.IsAbsolute()) {
    return std::nullopt;
  }
  base::FilePath extended =
      value.starts_with(kUncPrefix)
          ? base::FilePath(std::wstring(kExtendedUncPrefix) +
                           value.substr(kUncPrefix.size()))
          : base::FilePath(std::wstring(kExtendedPrefix) + value);
  // Apply the same root validation as for already-extended input (e.g. reject
  // a UNC path with an empty server name).
  if (!IsAllowedExtendedLengthRoot(
          std::wstring_view(extended.value()).substr(kExtendedPrefix.size()))) {
    return std::nullopt;
  }
  return extended;
}

std::optional<base::FilePath> ValidateConfigFilePath(
    const base::FilePath& path) {
  const std::optional<base::FilePath> raw_ext = ToExtendedLengthPath(path);
  if (!raw_ext.has_value() || raw_ext->value().ends_with(L'\\')) {
    return std::nullopt;
  }
  const std::optional<std::wstring> validated_ext =
      ValidateExtendedPathString(raw_ext->value());
  if (!validated_ext.has_value() ||
      validated_ext->size() <= GetExtendedRootLength(*validated_ext)) {
    return std::nullopt;
  }
  return base::FilePath(*validated_ext);
}

bool IsDescendantPath(const base::FilePath& root,
                      const base::FilePath& candidate) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  const std::optional<std::wstring> ext_root =
      ValidateExtendedPathComponents(root);
  const std::optional<std::wstring> ext_candidate =
      ValidateExtendedPathComponents(candidate);
  if (!ext_root.has_value() || !ext_candidate.has_value()) {
    return false;
  }
  if (ExtractRelativeComponents(*ext_root, *ext_candidate).has_value()) {
    return true;
  }

  base::expected<base::FilePath, ReadConfigFileError> canonical_root =
      OpenTrustedRootAndGetCanonicalPath(*ext_root, /*log_errors=*/false);
  if (!canonical_root.has_value()) {
    return false;
  }
  const std::optional<std::wstring> ext_canonical_root =
      ValidateExtendedPathComponents(*canonical_root);
  return ext_canonical_root.has_value() &&
         ExtractRelativeComponents(*ext_canonical_root, *ext_candidate)
             .has_value();
}

std::optional<base::FilePath> GetCanonicalPath(HANDLE handle) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  for (DWORD volume_flag : {static_cast<DWORD>(VOLUME_NAME_DOS),
                            static_cast<DWORD>(VOLUME_NAME_GUID)}) {
    const DWORD flags = FILE_NAME_NORMALIZED | volume_flag;
    std::vector<wchar_t> buffer(MAX_PATH);
    DWORD result = ::GetFinalPathNameByHandleW(
        handle, buffer.data(), static_cast<DWORD>(buffer.size()), flags);
    if (result >= buffer.size()) {
      // `result` is the required size, including the terminating null.
      buffer.resize(result);
      result = ::GetFinalPathNameByHandleW(
          handle, buffer.data(), static_cast<DWORD>(buffer.size()), flags);
    }
    if (result == 0) {
      const DWORD err = ::GetLastError();
      // `VOLUME_NAME_DOS` fails with `ERROR_PATH_NOT_FOUND` for volumes without
      // a drive letter or mount point; fall back to `VOLUME_NAME_GUID`.
      if (volume_flag == VOLUME_NAME_DOS && err == ERROR_PATH_NOT_FOUND) {
        continue;
      }
      LOG(ERROR) << "GetFinalPathNameByHandleW failed: "
                 << logging::SystemErrorCodeToString(err);
      return std::nullopt;
    }
    if (result >= buffer.size()) {
      // The path grew between the two calls. No Win32 error is set here.
      LOG(ERROR) << "GetFinalPathNameByHandleW reported a too-small buffer "
                 << "after resizing";
      return std::nullopt;
    }

    std::wstring final_path(buffer.data(), result);
    if (volume_flag == VOLUME_NAME_DOS) {
      if (final_path.starts_with(kExtendedUncPrefix)) {
        final_path = std::wstring(kUncPrefix) +
                     final_path.substr(kExtendedUncPrefix.size());
      } else if (final_path.starts_with(kExtendedPrefix)) {
        final_path = final_path.substr(kExtendedPrefix.size());
      }
    }
    return base::FilePath(std::move(final_path));
  }
  // Not reached: the `VOLUME_NAME_GUID` iteration always returns.
  return std::nullopt;
}

bool IsExpectedCanonicalPath(HANDLE handle,
                             const base::FilePath& expected_canonical) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  std::optional<base::FilePath> actual_canonical = GetCanonicalPath(handle);
  if (!actual_canonical.has_value()) {
    return false;
  }
  return MatchesExpectedCanonicalPath(*actual_canonical, expected_canonical);
}

// Note on trusted owners for config files (`allow_trusted_installer == false`):
// All Windows CRD config writers (the free function `WriteConfigSafe()` in
// `daemon_controller_delegate_win.cc`, used by both the elevated COM
// controller and `remoting_start_host.exe`) pass an explicit `O:BA` security
// descriptor to `CreateFileW`, so NTFS sets Owner to `BA` regardless of the
// machine's "Default owner for objects created by members of the Administrators
// group" policy. Individual user SIDs that happen to belong to `BA` are
// intentionally NOT treated as trusted owners because under UAC split-token,
// unelevated Medium-IL processes in an admin user's session create files owned
// by that user SID.
std::optional<SecurityDescriptorInspection> InspectFileSecurityDescriptor(
    HANDLE handle,
    const SecurityDescriptorPolicy& policy) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  std::optional<base::win::SecurityDescriptor> sd =
      base::win::SecurityDescriptor::FromHandle(
          handle, base::win::SecurityObjectType::kFile,
          OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION);
  if (!sd.has_value()) {
    PLOG(ERROR) << "Failed to read security descriptor";
    return std::nullopt;
  }
  if (!sd->owner().has_value()) {
    LOG(ERROR) << "Security descriptor has no owner";
    return std::nullopt;
  }

  const base::win::Sid local_system(base::win::WellKnownSid::kLocalSystem);
  const base::win::Sid administrators(
      base::win::WellKnownSid::kBuiltinAdministrators);
  const base::win::Sid creator_owner(base::win::WellKnownSid::kCreatorOwner);
  const std::optional<base::win::Sid> trusted_installer =
      policy.allow_trusted_installer
          ? base::win::Sid::FromSddlString(kTrustedInstallerSidString)
          : std::nullopt;
  auto is_trusted_principal = [&](PSID sid) {
    return local_system.Equal(sid) || administrators.Equal(sid) ||
           (trusted_installer.has_value() && trusted_installer->Equal(sid));
  };

  SecurityDescriptorInspection result;
  result.trusted_owner = is_trusted_principal(sd->owner()->GetPSID());

  if (!sd->dacl().has_value() || sd->dacl()->is_null()) {
    // Missing or NULL DACL (grants Everyone full access).
    return result;
  }
  // `AccessControlList` has no ACE iteration API, so walk the raw ACL.
  PACL dacl = sd->dacl()->get();

  ACL_SIZE_INFORMATION acl_info = {};
  if (!::GetAclInformation(dacl, &acl_info, sizeof(acl_info),
                           AclSizeInformation) ||
      acl_info.AceCount == 0) {
    return result;
  }

  constexpr GENERIC_MAPPING kFileGenericMapping = {
      FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE,
      FILE_ALL_ACCESS};

  bool has_system_allow = false;
  bool has_admin_allow = false;
  for (DWORD i = 0; i < acl_info.AceCount; ++i) {
    void* raw_ace = nullptr;
    if (!::GetAce(dacl, i, &raw_ace)) {
      PLOG(ERROR) << "GetAce failed";
      return std::nullopt;
    }
    const auto* header = static_cast<const ACE_HEADER*>(raw_ace);
    // None of the security descriptors written by CRD contain deny ACEs, so
    // any deny ACE (or other non-allow ACE type) is unexpected. Treating it as
    // unsafe ensures a planted deny ACE (which could lock out the installer or
    // a host process) does not survive inspection.
    if (header->AceType != ACCESS_ALLOWED_ACE_TYPE) {
      return result;
    }

    const auto* allow_ace = static_cast<const ACCESS_ALLOWED_ACE*>(raw_ace);
    PSID sid =
        const_cast<SID*>(reinterpret_cast<const SID*>(&allow_ace->SidStart));
    ACCESS_MASK mask = allow_ace->Mask;
    GENERIC_MAPPING mapping = kFileGenericMapping;
    ::MapGenericMask(&mask, &mapping);

    if ((header->AceFlags & INHERIT_ONLY_ACE) == 0) {
      if (local_system.Equal(sid) &&
          (mask & FILE_GENERIC_READ) == FILE_GENERIC_READ) {
        has_system_allow = true;
      }
      if (administrators.Equal(sid) &&
          (mask & FILE_GENERIC_READ) == FILE_GENERIC_READ) {
        has_admin_allow = true;
      }
    }

    if (is_trusted_principal(sid)) {
      continue;
    }
    if (policy.allow_inherit_only_creator_owner && creator_owner.Equal(sid) &&
        (header->AceFlags & INHERIT_ONLY_ACE) != 0) {
      continue;
    }
    if ((mask & ~policy.allowed_non_admin_mask) != 0) {
      return result;
    }
  }

  result.safe_dacl = has_system_allow && has_admin_allow;
  return result;
}

base::expected<base::win::ScopedHandle, DWORD> OpenEntryNoFollow(
    const base::FilePath& path,
    DWORD desired_access,
    DWORD share_mode,
    PrivilegedRetry privileged_retry) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  const std::optional<base::FilePath> long_path = ToExtendedLengthPath(path);
  if (!long_path.has_value()) {
    LOG(ERROR) << "Path cannot be converted to extended-length form: "
               << path.value();
    return base::unexpected(static_cast<DWORD>(ERROR_INVALID_NAME));
  }

  base::win::ScopedHandle handle(
      CreateFileNoFollow(*long_path, desired_access, share_mode));
  DWORD err = handle.is_valid() ? ERROR_SUCCESS : ::GetLastError();
  if (!handle.is_valid() && err == ERROR_ACCESS_DENIED &&
      privileged_retry == PrivilegedRetry::kBackupRestore) {
    ScopedBackupRestorePrivileges privileges;
    if (privileges.enabled()) {
      handle.Set(CreateFileNoFollow(*long_path, desired_access, share_mode));
      err = handle.is_valid() ? ERROR_SUCCESS : ::GetLastError();
    } else {
      LOG(ERROR) << "Access denied and backup/restore privileges are "
                 << "unavailable for " << path.value();
    }
  }
  if (!handle.is_valid()) {
    return base::unexpected(err);
  }

  if (::GetFileType(handle.Get()) != FILE_TYPE_DISK) {
    LOG(ERROR) << "Refusing to use a handle that is not a disk file or "
               << "directory: " << path.value();
    return base::unexpected(static_cast<DWORD>(ERROR_BAD_FILE_TYPE));
  }
  return handle;
}

bool WriteNonPropagatingSecurityDescriptor(
    HANDLE handle,
    const base::win::SecurityDescriptor& sd) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  // Fail closed: `kNonPropagatingSdInfo` always writes the owner, group, and
  // DACL. A missing DACL (no `SE_DACL_PRESENT`) or a NULL DACL would grant
  // Everyone full access, and a missing owner or group would make the write
  // fail.
  if (!sd.owner().has_value() || !sd.group().has_value() ||
      !sd.dacl().has_value() || sd.dacl()->is_null()) {
    LOG(ERROR) << "Refusing to write a security descriptor without an owner, "
               << "group, and non-NULL DACL";
    return false;
  }
  base::win::SecurityDescriptor protected_sd = sd.Clone();
  protected_sd.set_dacl_protected(true);
  SECURITY_DESCRIPTOR absolute_sd = protected_sd.ToAbsolute();

  // This intentionally does not use
  // `base::win::SecurityDescriptor::WriteToHandle()`: with
  // `SecurityObjectType::kFile` it calls `SetSecurityInfo(SE_FILE_OBJECT)`,
  // which walks existing (potentially attacker-controlled) children to
  // propagate inheritable ACEs. `SetKernelObjectSecurity` writes the security
  // descriptor to this object only.
  if (!::SetKernelObjectSecurity(handle, kNonPropagatingSdInfo, &absolute_sd)) {
    PLOG(ERROR) << "SetKernelObjectSecurity failed";
    return false;
  }
  return true;
}

bool ApplyNonPropagatingSdToVerifiedPath(
    const base::FilePath& path,
    const base::FilePath& expected_canonical_path,
    DWORD share_mode,
    const base::win::SecurityDescriptor& sd) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  constexpr DWORD kAccess = WRITE_DAC | WRITE_OWNER | FILE_READ_ATTRIBUTES;

  base::expected<base::win::ScopedHandle, DWORD> handle = OpenEntryNoFollow(
      path, kAccess, share_mode, PrivilegedRetry::kBackupRestore);
  if (!handle.has_value()) {
    LOG(ERROR) << "Failed to open entry to apply security descriptor: "
               << path.value() << ": "
               << logging::SystemErrorCodeToString(handle.error());
    return false;
  }

  BY_HANDLE_FILE_INFORMATION info = {};
  if (!::GetFileInformationByHandle(handle->Get(), &info)) {
    PLOG(ERROR) << "GetFileInformationByHandle failed for " << path.value();
    return false;
  }
  if ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
    LOG(ERROR) << "Refusing to apply security descriptor to reparse point: "
               << path.value();
    return false;
  }
  // `GetFinalPathNameByHandleW` reports the name used to open a hard link, so
  // reject multiply-linked files explicitly: applying `sd` would rewrite the
  // security descriptor of a file object shared with a path outside the tree.
  if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 &&
      info.nNumberOfLinks > 1) {
    LOG(ERROR) << "Refusing to apply security descriptor to hard-linked file: "
               << path.value();
    return false;
  }
  if (!IsExpectedCanonicalPath(handle->Get(), expected_canonical_path)) {
    return false;
  }

  if (!WriteNonPropagatingSecurityDescriptor(handle->Get(), sd)) {
    LOG(ERROR) << "Failed to apply security descriptor to " << path.value();
    return false;
  }
  return true;
}

base::expected<PinnedDirectoryChain, ReadConfigFileError> VerifyAndPinConfigDir(
    const base::FilePath& config_dir,
    const base::FilePath& trusted_root) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  std::optional<base::FilePath> effective_root =
      !trusted_root.empty() ? std::optional<base::FilePath>(trusted_root)
                            : GetLocalVolumeRoot(config_dir);
  if (!effective_root.has_value()) {
    LOG(ERROR) << "Unable to determine local root for directory: "
               << config_dir.value();
    return base::unexpected(ReadConfigFileError::kSecurityViolation);
  }
  base::expected<ResolvedDirectoryChain, ReadConfigFileError> resolved =
      ResolveTrustedRootAndComponents(*effective_root, config_dir);
  if (!resolved.has_value()) {
    return base::unexpected(resolved.error());
  }

  PinnedDirectoryChain chain;
  chain.handles.reserve(resolved->components.size());
  base::FilePath current_path = resolved->canonical_root;

  // `FILE_LIST_DIRECTORY` participates in NT share-mode checks so omitting
  // `FILE_SHARE_DELETE` rejects existing delete handles and prevents renames
  // while `chain` is held open.
  constexpr DWORD kPinAccess =
      FILE_LIST_DIRECTORY | READ_CONTROL | FILE_READ_ATTRIBUTES;
  constexpr DWORD kShareNoDelete = FILE_SHARE_READ | FILE_SHARE_WRITE;

  // Policy for intermediate ancestors below a trusted root (e.g.
  // `%ProgramData%\Google`): trusted owner and no non-admin delete,
  // delete-child, or permission/owner writes.
  constexpr SecurityDescriptorPolicy kAncestorDirPolicy = {
      .allow_trusted_installer = true,
      .allow_inherit_only_creator_owner = true,
      .allowed_non_admin_mask =
          ~ACCESS_MASK{DELETE | FILE_DELETE_CHILD | WRITE_DAC | WRITE_OWNER},
  };

  // Policy for the leaf configuration directory: trusted owner and at most
  // non-admin read/execute/traverse access (accepting both `kHostConfigDirSddl`
  // traverse-only and legacy `GRGX`).
  constexpr SecurityDescriptorPolicy kConfigDirPolicy = {
      .allow_trusted_installer = true,
      .allow_inherit_only_creator_owner = true,
      .allowed_non_admin_mask =
          FILE_GENERIC_READ | FILE_GENERIC_EXECUTE | SYNCHRONIZE,
  };

  for (size_t i = 0; i < resolved->components.size(); ++i) {
    const bool is_leaf = (i + 1 == resolved->components.size());
    current_path = current_path.Append(resolved->components[i]);

    base::expected<base::win::ScopedHandle, DWORD> opened = OpenEntryNoFollow(
        current_path, kPinAccess, kShareNoDelete, PrivilegedRetry::kDisabled);
    if (!opened.has_value()) {
      LOG(ERROR) << "Failed to open and pin directory " << current_path.value()
                 << ": " << logging::SystemErrorCodeToString(opened.error());
      return base::unexpected(MapOpenError(opened.error()));
    }
    base::win::ScopedHandle handle = std::move(opened).value();

    BY_HANDLE_FILE_INFORMATION info = {};
    if (!::GetFileInformationByHandle(handle.Get(), &info)) {
      PLOG(ERROR) << "GetFileInformationByHandle failed for "
                  << current_path.value();
      return base::unexpected(ReadConfigFileError::kIoError);
    }
    if ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
      LOG(ERROR) << "Directory is a reparse point or non-directory: "
                 << current_path.value();
      return base::unexpected(ReadConfigFileError::kSecurityViolation);
    }
    std::optional<base::FilePath> canonical = GetCanonicalPath(handle.Get());
    if (!canonical.has_value()) {
      return base::unexpected(ReadConfigFileError::kIoError);
    }
    if (!MatchesExpectedCanonicalPath(*canonical, current_path)) {
      return base::unexpected(ReadConfigFileError::kSecurityViolation);
    }

    const SecurityDescriptorPolicy& policy =
        is_leaf ? kConfigDirPolicy : kAncestorDirPolicy;
    std::optional<SecurityDescriptorInspection> inspection =
        InspectFileSecurityDescriptor(handle.Get(), policy);
    if (!inspection.has_value() || !inspection->trusted_owner ||
        !inspection->safe_dacl) {
      LOG(ERROR) << "Directory failed ownership or DACL validation: "
                 << current_path.value();
      return base::unexpected(ReadConfigFileError::kSecurityViolation);
    }

    current_path = std::move(*canonical);
    chain.handles.push_back(std::move(handle));
  }

  chain.canonical_dir = std::move(current_path);
  return chain;
}

base::expected<std::string, ReadConfigFileError> ReadVerifiedConfigFile(
    const base::FilePath& path,
    size_t max_size,
    bool require_trusted_security,
    const base::FilePath& trusted_root) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  const std::optional<base::FilePath> validated_path =
      ValidateConfigFilePath(path);
  if (!validated_path.has_value()) {
    LOG(ERROR) << "Configuration file path is invalid: " << path.value();
    return base::unexpected(ReadConfigFileError::kSecurityViolation);
  }
  const std::wstring& validated_ext = validated_path->value();

  std::optional<PinnedDirectoryChain> pinned_chain;
  base::FilePath expected_file_canonical;
  base::FilePath open_path = *validated_path;
  if (require_trusted_security) {
    base::expected<PinnedDirectoryChain, ReadConfigFileError> verified_chain =
        VerifyAndPinConfigDir(path.DirName(), trusted_root);
    if (!verified_chain.has_value()) {
      return base::unexpected(verified_chain.error());
    }
    expected_file_canonical =
        verified_chain->canonical_dir.Append(path.BaseName());
    const std::optional<base::FilePath> verified_open_path =
        ToExtendedLengthPath(expected_file_canonical);
    if (!verified_open_path.has_value()) {
      LOG(ERROR) << "Verified configuration file path is invalid: "
                 << expected_file_canonical.value();
      return base::unexpected(ReadConfigFileError::kSecurityViolation);
    }
    open_path = *verified_open_path;
    pinned_chain = std::move(*verified_chain);
  } else if (!trusted_root.empty()) {
    base::expected<ResolvedDirectoryChain, ReadConfigFileError> resolved =
        ResolveTrustedRootAndComponents(trusted_root, path);
    if (!resolved.has_value()) {
      return base::unexpected(resolved.error());
    }
    expected_file_canonical = std::move(resolved->canonical_root);
    for (const auto& component : resolved->components) {
      expected_file_canonical = expected_file_canonical.Append(component);
    }
    const std::optional<base::FilePath> resolved_open_path =
        ToExtendedLengthPath(expected_file_canonical);
    if (!resolved_open_path.has_value()) {
      LOG(ERROR) << "Resolved configuration file path is invalid: "
                 << expected_file_canonical.value();
      return base::unexpected(ReadConfigFileError::kSecurityViolation);
    }
    open_path = *resolved_open_path;
  } else {
    constexpr std::wstring_view kExtendedVolumePrefix = L"\\\\?\\Volume{";
    if (base::StartsWith(validated_ext, kExtendedVolumePrefix,
                         base::CompareCase::INSENSITIVE_ASCII)) {
      const size_t root_len = GetExtendedRootLength(validated_ext);
      const std::wstring ext_volume_root(
          std::wstring_view(validated_ext).substr(0, root_len));
      base::expected<base::FilePath, ReadConfigFileError> canonical_root =
          OpenTrustedRootAndGetCanonicalPath(ext_volume_root,
                                             /*log_errors=*/true);
      if (!canonical_root.has_value()) {
        return base::unexpected(canonical_root.error());
      }
      expected_file_canonical = std::move(*canonical_root);
      for (const auto& component : SplitValidatedRemainder(
               std::wstring_view(validated_ext).substr(root_len))) {
        expected_file_canonical = expected_file_canonical.Append(component);
      }
    } else {
      expected_file_canonical = ExtendedToCanonicalForm(validated_ext);
    }
  }

  // Omit `FILE_SHARE_WRITE` so an open write handle (including a retained
  // handle from before DACL hardening or an active in-place writer) fails with
  // `ERROR_SHARING_VIOLATION` (`kTransientError`) instead of causing a TOCTOU
  // or torn read, while still allowing concurrent readers and atomic
  // rename-replace.
  constexpr DWORD kShareReadDelete = FILE_SHARE_READ | FILE_SHARE_DELETE;
  const DWORD desired_access = FILE_READ_DATA | FILE_READ_ATTRIBUTES |
                               (require_trusted_security ? READ_CONTROL : 0u);
  base::expected<base::win::ScopedHandle, DWORD> opened = OpenEntryNoFollow(
      open_path, desired_access, kShareReadDelete, PrivilegedRetry::kDisabled);
  if (!opened.has_value()) {
    if (opened.error() != ERROR_FILE_NOT_FOUND &&
        opened.error() != ERROR_PATH_NOT_FOUND) {
      LOG(ERROR) << "Failed to open configuration file " << path.value() << ": "
                 << logging::SystemErrorCodeToString(opened.error());
    }
    return base::unexpected(MapOpenError(opened.error()));
  }
  base::win::ScopedHandle file_handle = std::move(opened).value();

  BY_HANDLE_FILE_INFORMATION info = {};
  if (!::GetFileInformationByHandle(file_handle.Get(), &info)) {
    PLOG(ERROR) << "GetFileInformationByHandle failed for " << path.value();
    return base::unexpected(ReadConfigFileError::kIoError);
  }
  if ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
    LOG(ERROR) << "Configuration file is a reparse point: " << path.value();
    return base::unexpected(ReadConfigFileError::kSecurityViolation);
  }
  if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
    LOG(ERROR) << "Configuration path is a directory: " << path.value();
    return base::unexpected(ReadConfigFileError::kSecurityViolation);
  }
  if (info.nNumberOfLinks > 1) {
    LOG(ERROR) << "Configuration file has multiple hard links: "
               << path.value();
    return base::unexpected(ReadConfigFileError::kSecurityViolation);
  }
  if (!IsExpectedCanonicalPath(file_handle.Get(), expected_file_canonical)) {
    return base::unexpected(ReadConfigFileError::kSecurityViolation);
  }

  if (require_trusted_security) {
    // Policy for reading configuration files: trusted owner and at most
    // non-admin read/execute access (rejecting any non-admin write, append,
    // delete, or metadata/ACL write rights).
    constexpr SecurityDescriptorPolicy kConfigFileReadPolicy = {
        .allow_trusted_installer = true,
        .allow_inherit_only_creator_owner = false,
        .allowed_non_admin_mask =
            FILE_GENERIC_READ | FILE_GENERIC_EXECUTE | SYNCHRONIZE,
    };
    std::optional<SecurityDescriptorInspection> inspection =
        InspectFileSecurityDescriptor(file_handle.Get(), kConfigFileReadPolicy);
    if (!inspection.has_value() || !inspection->trusted_owner ||
        !inspection->safe_dacl) {
      LOG(ERROR) << "Configuration file failed ownership or DACL validation: "
                 << path.value();
      return base::unexpected(ReadConfigFileError::kSecurityViolation);
    }
  }

  const uint64_t file_size =
      (uint64_t{info.nFileSizeHigh} << 32) | info.nFileSizeLow;
  if (file_size > max_size) {
    LOG(ERROR) << "Configuration file exceeds maximum size (" << max_size
               << " bytes): " << path.value();
    return base::unexpected(ReadConfigFileError::kIoError);
  }

  std::string content;
  content.reserve(static_cast<size_t>(file_size));
  std::array<char, 4096> buffer;
  while (true) {
    DWORD bytes_read = 0;
    if (!::ReadFile(file_handle.Get(), buffer.data(),
                    static_cast<DWORD>(buffer.size()), &bytes_read, nullptr)) {
      const DWORD err = ::GetLastError();
      PLOG(ERROR) << "ReadFile failed for " << path.value();
      return base::unexpected(IsTransientSharingError(err)
                                  ? ReadConfigFileError::kTransientError
                                  : ReadConfigFileError::kIoError);
    }
    if (bytes_read == 0) {
      break;
    }
    if (bytes_read > max_size - content.size()) {
      LOG(ERROR) << "Configuration file grew beyond maximum size (" << max_size
                 << " bytes): " << path.value();
      return base::unexpected(ReadConfigFileError::kIoError);
    }
    content.append(buffer.data(), bytes_read);
  }

  return content;
}

}  // namespace remoting
