// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_REMOTE_COCOA_COMMON_FILE_PATH_WITH_ACCESS_GRANT_H_
#define COMPONENTS_REMOTE_COCOA_COMMON_FILE_PATH_WITH_ACCESS_GRANT_H_

#include <stdint.h>

#include <vector>

#include "base/byte_size.h"
#include "base/component_export.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"

namespace mojo {
template <typename DataViewType, typename T>
struct StructTraits;
}  // namespace mojo

namespace remote_cocoa {

namespace mojom {
class FilePathWithAccessGrantDataView;
}  // namespace mojom

// Kill switch for creating and acquiring macOS per-file access grants when
// sending user-selected/dropped/opened files from an out-of-process app shim to
// the browser process.
COMPONENT_EXPORT(REMOTE_COCOA_COMMON_FILE_PATH_WITH_ACCESS_GRANT)
BASE_DECLARE_FEATURE(kMacAppShimFileAccessGrants);

// Upper bound on serialized access grant bytes accepted over Mojo IPC.
// Serialized plain `NSURL` bookmarks for local files/directories are typically
// ~1 KiB.
inline constexpr base::ByteSize kMaxFileAccessGrantSize = base::KiB(64);

// A macOS `base::FilePath` optionally paired with an opaque serialized file
// access grant (implemented via plain `NSURL` bookmark data).
//
// When a user selects, drops, or opens existing files/directories in an
// out-of-process macOS PWA app shim, macOS grants per-file TCC access
// (`com.apple.macl`) only to the app shim process. Sending a
// `FilePathWithAccessGrant` over Mojo and calling `AcquireAccess()` in the
// browser process stamps the browser into `com.apple.macl` so subsequent
// browser-side access to those existing files/directories succeeds without TCC
// prompts.
//
// Grant creation and acquisition are explicit (never performed as hidden side
// effects in Mojo `StructTraits`) and best-effort: nonexistent paths (e.g., new
// files in `NSSavePanel`) or unresolvable grants still preserve the original
// `base::FilePath`.
class COMPONENT_EXPORT(REMOTE_COCOA_COMMON_FILE_PATH_WITH_ACCESS_GRANT)
    FilePathWithAccessGrant {
 public:
  FilePathWithAccessGrant();

  // Constructs with `path` and no access grant (e.g., for in-process windows or
  // unit tests). Performs no filesystem or Foundation calls.
  explicit FilePathWithAccessGrant(base::FilePath path);

  FilePathWithAccessGrant(const FilePathWithAccessGrant&);
  FilePathWithAccessGrant& operator=(const FilePathWithAccessGrant&);
  FilePathWithAccessGrant(FilePathWithAccessGrant&&) noexcept;
  FilePathWithAccessGrant& operator=(FilePathWithAccessGrant&&) noexcept;
  ~FilePathWithAccessGrant();

  bool operator==(const FilePathWithAccessGrant&) const = default;

  // Creates a `FilePathWithAccessGrant` carrying a best-effort macOS file
  // access grant for `path`. If the kill switch is disabled, `path` is empty or
  // relative, does not exist, or grant creation fails, `access_grant()` is
  // empty while `path` is preserved.
  static FilePathWithAccessGrant CreateWithAccessGrant(base::FilePath path);

  // Constructs with caller-supplied raw grant bytes for unit tests.
  static FilePathWithAccessGrant CreateWithRawAccessGrantForTesting(
      base::FilePath path,
      std::vector<uint8_t> access_grant);

  // Installs a test callback invoked whenever `AcquireAccess()` attempts to
  // acquire a non-empty grant. Pass a null callback to clear.
  static void SetAcquireAccessCallbackForTesting(
      base::RepeatingCallback<void(const base::FilePath&)> callback);

  // Best-effort acquires `access_grant_` to transfer `com.apple.macl` access to
  // the current process without showing UI, mounting volumes, or retaining an
  // implicit security-scoped reference. Never modifies `path_` (preserving
  // symlinks). Returns true iff the kill switch is enabled, an access grant was
  // present, and acquisition succeeded.
  bool AcquireAccess() const;

  // Accesses the stored path without acquiring any grant. Intended for Mojo
  // `StructTraits` serialization, pre-acquisition path validation, and tests.
  const base::FilePath& path_without_acquiring_access() const { return path_; }

  bool has_access_grant() const { return !access_grant_.empty(); }

  const std::vector<uint8_t>& access_grant() const { return access_grant_; }

 private:
  friend struct mojo::StructTraits<mojom::FilePathWithAccessGrantDataView,
                                   FilePathWithAccessGrant>;

  FilePathWithAccessGrant(base::FilePath path,
                          std::vector<uint8_t> access_grant);

  base::FilePath path_;
  std::vector<uint8_t> access_grant_;
};

// Convenience helpers for converting vectors of `base::FilePath` to/from
// `FilePathWithAccessGrant`.
COMPONENT_EXPORT(REMOTE_COCOA_COMMON_FILE_PATH_WITH_ACCESS_GRANT)
std::vector<FilePathWithAccessGrant> CreateFilePathsWithAccessGrants(
    base::span<const base::FilePath> paths);

COMPONENT_EXPORT(REMOTE_COCOA_COMMON_FILE_PATH_WITH_ACCESS_GRANT)
std::vector<FilePathWithAccessGrant> WrapFilePathsWithoutAccessGrants(
    base::span<const base::FilePath> paths);

COMPONENT_EXPORT(REMOTE_COCOA_COMMON_FILE_PATH_WITH_ACCESS_GRANT)
std::vector<base::FilePath> AcquireAccessAndExtractFilePaths(
    base::span<const FilePathWithAccessGrant> files);

}  // namespace remote_cocoa

#endif  // COMPONENTS_REMOTE_COCOA_COMMON_FILE_PATH_WITH_ACCESS_GRANT_H_
