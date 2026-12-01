// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/support_tool/data_collector_utils.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/threading/thread_restrictions.h"
#include "build/build_config.h"
#include "chrome/browser/support_tool/data_collector.h"

namespace {

// Returns true if `path` is "." or starts with "./" (or ".\\" on Windows),
// which `base::FilePath::GetComponents()` strips.
bool StartsWithCurrentDirSegment(const base::FilePath& path) {
  const base::FilePath::StringType& raw = path.value();
  if (raw == base::FilePath::kCurrentDirectory ||
      raw.starts_with(FILE_PATH_LITERAL("./"))) {
    return true;
  }
#if BUILDFLAG(IS_WIN)
  if (raw.starts_with(FILE_PATH_LITERAL(".\\"))) {
    return true;
  }
#endif
  return false;
}

// Validates that `root_dir` is a clean path to an existing, non-symlink
// directory, returning it with trailing separators stripped.
std::optional<base::FilePath> NormalizeExistingRootDir(
    const base::FilePath& root_dir) {
  base::FilePath stripped = root_dir.StripTrailingSeparators();
  if (stripped.empty() || stripped.ReferencesParent() ||
      StartsWithCurrentDirSegment(stripped)) {
    return std::nullopt;
  }
  if (std::ranges::contains(
          stripped.GetComponents(),
          base::FilePath::StringViewType(base::FilePath::kCurrentDirectory))) {
    return std::nullopt;
  }
  if (base::IsLink(stripped) || !base::DirectoryExists(stripped)) {
    return std::nullopt;
  }
  return stripped;
}

// Returns true if `relative_path` passes whole-path safety checks before
// splitting into components.
bool IsSafeRelativePath(const base::FilePath& relative_path,
                        bool allow_trailing_separator) {
  if (relative_path.IsAbsolute() || relative_path.ReferencesParent() ||
      StartsWithCurrentDirSegment(relative_path)) {
    return false;
  }
  if (!allow_trailing_separator && relative_path.EndsWithSeparator()) {
    return false;
  }
  return true;
}

// Returns true if a single path component is safe to append under a root
// directory (not empty, ".", "..", separator-prefixed, or a Windows drive/ADS).
bool IsSafePathComponent(base::FilePath::StringViewType component) {
  if (component.empty() || component == base::FilePath::kCurrentDirectory ||
      component == base::FilePath::kParentDirectory ||
      base::FilePath::IsSeparator(component[0])) {
    return false;
  }
#if BUILDFLAG(IS_WIN)
  // Reject drive-relative prefixes (e.g. "C:foo") and NTFS alternate data
  // stream separators (':'). POSIX/ChromeOS allow ':' in log keys.
  if (component.find(FILE_PATH_LITERAL(':')) !=
      base::FilePath::StringViewType::npos) {
    return false;
  }
#endif  // BUILDFLAG(IS_WIN)
  return true;
}

// Splits `relative_path` into validated path components, or returns
// std::nullopt if any path or component check fails.
std::optional<std::vector<base::FilePath::StringType>>
ExtractSafeRelativeComponents(const base::FilePath& relative_path,
                              bool allow_empty,
                              bool allow_trailing_separator) {
  if (relative_path.empty()) {
    if (!allow_empty) {
      return std::nullopt;
    }
    return std::vector<base::FilePath::StringType>();
  }
  if (!IsSafeRelativePath(relative_path, allow_trailing_separator)) {
    return std::nullopt;
  }
  std::vector<base::FilePath::StringType> components =
      relative_path.GetComponents();
  if (components.empty() ||
      !std::ranges::all_of(components, IsSafePathComponent)) {
    return std::nullopt;
  }
  return components;
}

// Ensures each subdirectory in `components` under `root_dir` exists as a real
// directory (not a symlink/junction or file), returning the final directory
// path on success.
std::optional<base::FilePath> EnsureSubdirectories(
    const base::FilePath& root_dir,
    base::span<const base::FilePath::StringType> components) {
  base::FilePath current = root_dir;
  for (const auto& component : components) {
    current = current.Append(component);
    if (base::IsLink(current)) {
      return std::nullopt;
    }
    if (!base::DirectoryExists(current)) {
      if (base::PathExists(current) || !base::CreateDirectory(current) ||
          base::IsLink(current)) {
        return std::nullopt;
      }
    }
  }
  return current;
}

}  // namespace

void MergePIIMaps(PIIMap& out_pii_map, const PIIMap& from_pii_map) {
  for (auto& pii_data : from_pii_map) {
    out_pii_map[pii_data.first].insert(pii_data.second.begin(),
                                       pii_data.second.end());
  }
}

namespace support_tool {

bool CreateSubdirectoryNoFollow(const base::FilePath& root_dir,
                                const base::FilePath& relative_subdir) {
  base::AssertBlockingAllowed();
  std::optional<base::FilePath> normalized_root =
      NormalizeExistingRootDir(root_dir);
  std::optional<std::vector<base::FilePath::StringType>> components =
      ExtractSafeRelativeComponents(relative_subdir, /*allow_empty=*/true,
                                    /*allow_trailing_separator=*/true);
  if (!normalized_root || !components) {
    return false;
  }
  return EnsureSubdirectories(*normalized_root, *components).has_value();
}

bool WriteNewFileUnderDirectory(const base::FilePath& root_dir,
                                const base::FilePath& relative_path,
                                std::string_view data) {
  base::AssertBlockingAllowed();
  std::optional<base::FilePath> normalized_root =
      NormalizeExistingRootDir(root_dir);
  std::optional<std::vector<base::FilePath::StringType>> components =
      ExtractSafeRelativeComponents(relative_path, /*allow_empty=*/false,
                                    /*allow_trailing_separator=*/false);
  if (!normalized_root || !components) {
    return false;
  }

  const base::span<const base::FilePath::StringType> parent_dirs =
      base::span(*components).first(components->size() - 1);
  std::optional<base::FilePath> parent_dir =
      EnsureSubdirectories(*normalized_root, parent_dirs);
  if (!parent_dir) {
    return false;
  }

  const base::FilePath dest_path = parent_dir->Append(components->back());
  if (base::IsLink(dest_path)) {
    return false;
  }

  uint32_t flags = base::File::FLAG_CREATE | base::File::FLAG_WRITE;
#if BUILDFLAG(IS_POSIX)
  flags |= base::File::FLAG_NO_FOLLOW;
#elif BUILDFLAG(IS_WIN)
  flags |= base::File::FLAG_WIN_EXCLUSIVE_READ |
           base::File::FLAG_WIN_EXCLUSIVE_WRITE |
           base::File::FLAG_CAN_DELETE_ON_CLOSE;
#endif
  base::File file(dest_path, flags);
  if (!file.IsValid()) {
    return false;
  }
  if (!file.WriteAtCurrentPosAndCheck(base::as_byte_span(data))) {
#if BUILDFLAG(IS_WIN)
    file.DeleteOnClose(true);
    file.Close();
#else
    file.Close();
    base::DeleteFile(dest_path);
#endif
    return false;
  }
  return true;
}

}  // namespace support_tool
