// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/public/common/download_path_reservation_tracker.h"

#include <stddef.h>
#include <stdint.h>

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/i18n/time_formatting.h"
#include "base/i18n/timezone.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/task/lazy_thread_pool_task_runner.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/download/public/common/download_features.h"
#include "components/download/public/common/download_item.h"
#include "components/filename_generation/filename_generation.h"
#include "net/base/filename_util.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/download/internal/common/android/download_collection_bridge.h"
#else
#include <algorithm>
#include <optional>
#include <ranges>

#include "base/files/safe_base_name.h"
#include "base/uuid.h"
#endif

#if BUILDFLAG(IS_WIN)
#include <windows.h>
#elif (BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)) && !BUILDFLAG(IS_ANDROID)
#include <errno.h>
#include <sys/stat.h>

#include "base/files/file.h"
#endif

namespace download {

namespace {

#if !BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kEnforceDownloadPathContainment, base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// Identifier for a `DownloadItem` to scope the lifetime for references.
// `ReservationKey` is derived from `DownloadItem*`, used in comparison only,
// and are never deferenced.
using ReservationKey = std::uintptr_t;
typedef std::map<ReservationKey, base::FilePath> ReservationMap;

// The length of the suffix string we append for an intermediate file name.
// In the file name truncation, we keep the margin to append the suffix.
// TODO(kinaba): remove the margin. The user should be able to set maximum
// possible filename.
const size_t kIntermediateNameSuffixLength = sizeof(".crdownload") - 1;

#if BUILDFLAG(IS_WIN)
// On windows, zone identifier is appended to the downloaded file name during
// annotation. That increases the length of the final target path.
const size_t kZoneIdentifierLength = sizeof(":Zone.Identifier") - 1;
#endif  // BUILDFLAG(IS_WIN)

// Map of download path reservations. Each reserved path is associated with a
// ReservationKey=DownloadItem*. This object is destroyed in |Revoke()| when
// there are no more reservations.
ReservationMap* g_reservation_map = nullptr;

base::LazyThreadPoolSequencedTaskRunner g_sequenced_task_runner =
    LAZY_THREAD_POOL_SEQUENCED_TASK_RUNNER_INITIALIZER(
        base::TaskTraits(base::MayBlock()));

// Observes a DownloadItem for changes to its target path and state. Updates or
// revokes associated download path reservations as necessary. Created, invoked
// and destroyed on the UI thread.
class DownloadItemObserver : public DownloadItem::Observer,
                             public base::SupportsUserData::Data {
 public:
  explicit DownloadItemObserver(DownloadItem* download_item);

  DownloadItemObserver(const DownloadItemObserver&) = delete;
  DownloadItemObserver& operator=(const DownloadItemObserver&) = delete;

  ~DownloadItemObserver() override;

 private:
  // DownloadItem::Observer
  void OnDownloadUpdated(DownloadItem* download) override;
  void OnDownloadDestroyed(DownloadItem* download) override;

  raw_ptr<DownloadItem> download_item_;

  // Last known target path for the download.
  base::FilePath last_target_path_;

  static const int kUserDataKey;
};

// Returns true if the given path is in use by a path reservation,
// and has a different key than |item| if it is not null. Called on the task
// runner returned by DownloadPathReservationTracker::GetTaskRunner().
bool IsPathReservedInternal(const base::FilePath& path, ReservationKey item) {
  // No reservation map => no reservations.
  if (!g_reservation_map)
    return false;

  for (ReservationMap::const_iterator iter = g_reservation_map->begin();
       iter != g_reservation_map->end(); ++iter) {
    if ((!item || iter->first != item) &&
        base::FilePath::CompareEqualIgnoreCase(iter->second.value(),
                                               path.value())) {
      return true;
    }
  }
  return false;
}

// Returns true if the given path is in use by a path reservation,
// and has a different key than |item|. Called on the task
// runner returned by DownloadPathReservationTracker::GetTaskRunner().
bool IsAdditionalPathReserved(const base::FilePath& path, ReservationKey item) {
#if BUILDFLAG(IS_ANDROID)
  // If download collection is used, only file name needs to be
  // unique.
  if (DownloadCollectionBridge::ShouldPublishDownload(path)) {
    return IsPathReservedInternal(path.BaseName(), item);
  }
#endif  // BUILDFLAG(IS_ANDROID)  // No reservation map => no reservations.
  return IsPathReservedInternal(path, item);
}

// Returns true if the given path is in use by a path reservation.
bool IsPathReserved(const base::FilePath& path) {
  return IsAdditionalPathReserved(path, /*item=*/0);
}

// Returns true if the given path is in use by any path reservation or the
// file system. Called on the task runner returned by
// DownloadPathReservationTracker::GetTaskRunner().
bool IsPathInUse(const base::FilePath& path) {
  // If there is a reservation, then the path is in use.
  if (IsPathReserved(path))
    return true;

#if (BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)) && !BUILDFLAG(IS_ANDROID)
  // On POSIX, `base::PathExists` returns false for dangling symlinks, whereas
  // `ReplaceFileWithPermissions` opens a missing destination path before
  // moving. Use a single `lstat` to detect regular files, directories, valid
  // symlinks, and dangling symlinks without doubling blocking syscalls.
  if (base::FeatureList::IsEnabled(kEnforceDownloadPathContainment)) {
    base::stat_wrapper_t st;
    return base::File::Lstat(path, &st) == 0;
  }
#endif

  // If the path exists in the file system, then the path is in use.
  if (base::PathExists(path))
    return true;

#if BUILDFLAG(IS_ANDROID)
  // If download collection is used, only file name needs to be
  // unique.
  if (DownloadCollectionBridge::ShouldPublishDownload(path))
    return DownloadCollectionBridge::FileNameExists(path.BaseName());
#endif
  return false;
}

// Create a unique filename by appending a uniquifier. Modifies |path| in place
// if successful and returns true. Otherwise |path| is left unmodified and
// returns false.
bool CreateUniqueFilename(int max_path_component_length,
                          const base::Time& download_start_time,
                          base::FilePath* path) {
  // Try every numeric uniquifier. Then make one attempt with the timestamp.
  for (int uniquifier = 1;
       uniquifier <= DownloadPathReservationTracker::kMaxUniqueFiles + 1;
       ++uniquifier) {
    // Append uniquifier.
    std::string suffix;
    if (uniquifier > DownloadPathReservationTracker::kMaxUniqueFiles) {
      std::string formatted = base::TimeFormatAsIso8601WithTimeZone(
          download_start_time, base::i18n::TimeZone::Default(),
          /*include_offset_suffix=*/false);
      std::erase(formatted, ':');
      suffix = " - " + formatted;
    } else {
      suffix = base::StringPrintf(" (%d)", uniquifier);
    }

    base::FilePath path_to_check(*path);
    // If the name length limit is available (max_length != -1), and the
    // the current name exceeds the limit, truncate.
    if (max_path_component_length != -1) {
#if BUILDFLAG(IS_WIN)
      int limit =
          max_path_component_length -
          std::max(kIntermediateNameSuffixLength, kZoneIdentifierLength) -
          suffix.size();
#else
      int limit = max_path_component_length - kIntermediateNameSuffixLength -
                  suffix.size();
#endif  // BUILDFLAG(IS_WIN)
      // If truncation failed, give up uniquification.
      if (limit <= 0 ||
          !filename_generation::TruncateFilename(&path_to_check, limit))
        break;
    }
    path_to_check = path_to_check.InsertBeforeExtensionASCII(suffix);

    if (!IsPathInUse(path_to_check)) {
      *path = path_to_check;
      return true;
    }
  }

  return false;
}

struct CreateReservationInfo {
  ReservationKey key;
  base::FilePath source_path;
  base::FilePath suggested_path;
  base::FilePath default_download_path;
  base::FilePath temporary_path;
  base::FilePath containment_directory;
  base::FilePath fallback_directory;  // directory to use when target path
                                      // cannot be used.
  bool create_target_directory = false;
  base::Time start_time;
  DownloadPathReservationTracker::FilenameConflictAction conflict_action;
  bool is_transient = false;
  bool is_forced_path = false;
  // Whether the download has previously prompted or been interrupted. When no
  // explicit `containment_directory` is provided, this preserves a target path
  // whose directory already resides lexically outside `default_download_path`.
  bool is_user_selected_path = false;
};

// Check if |target_path| is writable.
bool IsPathWritable(const CreateReservationInfo& info,
                    const base::FilePath& target_path) {
  if (base::PathIsWritable(target_path.DirName()))
    return true;
  // If a temporary file is already created under the same dir as |target_path|,
  // return true. This is to avoid the windows network share issue. See
  // http://crbug.com/383765.
  return !info.temporary_path.empty() &&
         info.temporary_path.DirName() == target_path.DirName();
}

// Called when reservation conflicts happen. Returns the result on whether the
// conflict can be resolved, and uniquifying the file name if necessary.
PathValidationResult ResolveReservationConflicts(
    const CreateReservationInfo& info,
    int max_path_component_length,
    base::FilePath* target_path) {
  switch (info.conflict_action) {
    case DownloadPathReservationTracker::UNIQUIFY:
      return CreateUniqueFilename(max_path_component_length, info.start_time,
                                  target_path)
                 ? PathValidationResult::SUCCESS_RESOLVED_CONFLICT
                 : PathValidationResult::CONFLICT;

    case DownloadPathReservationTracker::OVERWRITE:
      if (IsPathReserved(*target_path))
        return PathValidationResult::CONFLICT;
      return PathValidationResult::SUCCESS;

    case DownloadPathReservationTracker::PROMPT:
      return PathValidationResult::CONFLICT;
  }
  NOTREACHED();
}

#if !BUILDFLAG(IS_ANDROID)
constexpr base::FilePath::CharType kFallbackDownloadFileName[] =
    FILE_PATH_LITERAL("download");

bool ArePathComponentsEqual(base::FilePath::StringViewType a,
                            base::FilePath::StringViewType b) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_APPLE)
  return base::FilePath::CompareEqualIgnoreCase(a, b);
#else
  return a == b;
#endif
}

std::vector<base::FilePath::StringType> GetNormalizedComponents(
    const base::FilePath& path) {
  std::vector<base::FilePath::StringType> components =
      path.NormalizePathSeparators().GetComponents();
  std::erase(components, base::FilePath::kCurrentDirectory);
  return components;
}

bool MatchPathPrefix(const base::FilePath& parent_path,
                     const base::FilePath& child_path,
                     bool require_equal) {
  if (parent_path.empty() || child_path.empty()) {
    return false;
  }
  // Zero-copy fast path for exact matches and standard parent/child paths.
  if (child_path == parent_path) {
    return true;
  }
  if (!require_equal && parent_path.IsParent(child_path)) {
    return true;
  }

  const std::vector<base::FilePath::StringType> parent_components =
      GetNormalizedComponents(parent_path);
  const std::vector<base::FilePath::StringType> child_components =
      GetNormalizedComponents(child_path);
  if (parent_components.empty()) {
    return false;
  }
  if (require_equal ? parent_components.size() != child_components.size()
                    : parent_components.size() > child_components.size()) {
    return false;
  }
  return std::equal(parent_components.begin(), parent_components.end(),
                    child_components.begin(), ArePathComponentsEqual);
}

bool IsPathInsideOrEqual(const base::FilePath& parent_dir,
                         const base::FilePath& child_path) {
  return MatchPathPrefix(parent_dir, child_path, /*require_equal=*/false);
}

bool ArePathsEqual(const base::FilePath& a, const base::FilePath& b) {
  return MatchPathPrefix(a, b, /*require_equal=*/true);
}

// Lightweight existence/link probe to avoid calling `base::NormalizeFilePath()`
// on every missing trailing path component.
enum class PathProbeStatus {
  kMissing,
  kExistsNonLink,
  kExistsMaybeLink,
  kError,
};

PathProbeStatus ProbePath(const base::FilePath& path) {
#if BUILDFLAG(IS_WIN)
  DWORD attributes = ::GetFileAttributes(path.value().c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) {
    DWORD error = ::GetLastError();
    return (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
               ? PathProbeStatus::kMissing
               : PathProbeStatus::kError;
  }
  return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0
             ? PathProbeStatus::kExistsMaybeLink
             : PathProbeStatus::kExistsNonLink;
#elif BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
  base::stat_wrapper_t st;
  if (base::File::Lstat(path, &st) != 0) {
    return (errno == ENOENT || errno == ENOTDIR) ? PathProbeStatus::kMissing
                                                 : PathProbeStatus::kError;
  }
  return S_ISLNK(st.st_mode) ? PathProbeStatus::kExistsMaybeLink
                             : PathProbeStatus::kExistsNonLink;
#endif
}

// Resolves symlinks and junctions in `path` even when trailing components do
// not yet exist on disk (or lack read access) by canonicalizing the deepest
// normalizable ancestor via `base::NormalizeFilePath()` and appending the
// remaining relative components. Returns an empty path if `path` traverses a
// dangling or unresolvable link/junction or contains unresolved parent
// references.
base::FilePath ResolveBoundaryPath(const base::FilePath& path) {
  if (path.empty()) {
    return base::FilePath();
  }
  base::FilePath current =
      path.NormalizePathSeparators().StripTrailingSeparators();
  std::vector<base::FilePath::StringType> suffix_components;
  base::FilePath resolved_path;
  while (true) {
    PathProbeStatus status = ProbePath(current);
    if (status == PathProbeStatus::kError) {
      return base::FilePath();
    }
    if (status == PathProbeStatus::kExistsNonLink ||
        status == PathProbeStatus::kExistsMaybeLink) {
      if (base::NormalizeFilePath(current, &resolved_path)) {
        break;
      }
#if BUILDFLAG(IS_WIN)
      if (status == PathProbeStatus::kExistsMaybeLink &&
          base::IsLink(current)) {
        return base::FilePath();
      }
#else
      if (status == PathProbeStatus::kExistsMaybeLink) {
        return base::FilePath();
      }
#endif
    }
    base::FilePath base_name = current.BaseName();
    if (base_name.ReferencesParent()) {
      return base::FilePath();
    }
    if (!base_name.empty() &&
        base_name.value() != base::FilePath::kCurrentDirectory) {
      suffix_components.push_back(base_name.value());
    }
    base::FilePath parent = current.DirName();
    if (parent == current || parent.empty()) {
      return base::FilePath();
    }
    current = std::move(parent);
  }

  for (const auto& component : std::views::reverse(suffix_components)) {
    resolved_path = resolved_path.Append(component);
  }
  return resolved_path.StripTrailingSeparators();
}

// Lazily resolves and caches a containment directory for the lifetime of a
// single `ValidatePathAndResolveConflicts()` call.
class ContainmentResolver {
 public:
  explicit ContainmentResolver(base::FilePath containment_dir)
      : containment_dir_(std::move(containment_dir)) {}

  const base::FilePath& dir() const { return containment_dir_; }

  const base::FilePath& GetResolvedDir() {
    if (!resolved_dir_.has_value()) {
      resolved_dir_ = ResolveBoundaryPath(containment_dir_);
    }
    return *resolved_dir_;
  }

 private:
  base::FilePath containment_dir_;
  std::optional<base::FilePath> resolved_dir_;
};

bool ShouldEnforceContainment(const CreateReservationInfo& info,
                              ContainmentResolver& containment,
                              const base::FilePath& target_path) {
  if (info.is_transient || info.is_forced_path || containment.dir().empty()) {
    return false;
  }
  if (!info.is_user_selected_path || !info.containment_directory.empty() ||
      target_path.ReferencesParent()) {
    return true;
  }
  const base::FilePath target_dir = target_path.DirName();
  if (IsPathInsideOrEqual(containment.dir(), target_dir)) {
    return true;
  }
  const base::FilePath& resolved_containment_dir = containment.GetResolvedDir();
  return !resolved_containment_dir.empty() &&
         resolved_containment_dir != containment.dir() &&
         IsPathInsideOrEqual(resolved_containment_dir, target_dir);
}

bool DoesPathEscapeContainment(ContainmentResolver& containment,
                               const base::FilePath& candidate_path) {
  if (containment.dir().empty()) {
    return false;
  }
  const bool candidate_has_parent_ref = candidate_path.ReferencesParent();
  if (candidate_has_parent_ref && !containment.dir().ReferencesParent()) {
    return true;
  }
  if (!candidate_has_parent_ref &&
      ArePathsEqual(containment.dir(), candidate_path)) {
    return false;
  }
  const base::FilePath& resolved_containment_dir = containment.GetResolvedDir();
  if (resolved_containment_dir.empty()) {
    // Fail closed when `containment_dir` cannot be canonicalized (e.g. a
    // dangling symlink/junction or path resolution error).
    return true;
  }
  base::FilePath resolved_target = ResolveBoundaryPath(candidate_path);
  if (resolved_target.empty()) {
    // Fail closed when `containment_dir` resolved cleanly but `candidate_path`
    // cannot be canonicalized (e.g. dangling link/junction or symlink loop).
    return true;
  }
  return !IsPathInsideOrEqual(resolved_containment_dir, resolved_target);
}
#endif  // !BUILDFLAG(IS_ANDROID)

void SelectFallbackTargetPath(const CreateReservationInfo& info,
                              base::FilePath& target_path) {
  if (!info.default_download_path.empty() &&
      target_path.DirName() != info.default_download_path) {
    target_path = info.default_download_path.Append(target_path.BaseName());
  } else {
    target_path = info.fallback_directory.Append(target_path.BaseName());
  }
}

void MaybeCreateTargetDirectory(const CreateReservationInfo& info,
                                const base::FilePath& target_dir) {
  // Create target_dir if necessary and appropriate. target_dir may be the last
  // directory that the user selected in a FilePicker; if that directory has
  // since been removed, do NOT automatically re-create it. Only automatically
  // create the directory if it is the default Downloads directory or if the
  // caller explicitly requested automatic directory creation.
  if (!base::DirectoryExists(target_dir) &&
      (info.create_target_directory ||
       (!info.default_download_path.empty() &&
        (info.default_download_path == target_dir)))) {
    base::CreateDirectory(target_dir);
  }
}

#if !BUILDFLAG(IS_ANDROID)
base::FilePath GetSafeBaseName(const base::FilePath& path) {
  std::optional<base::SafeBaseName> safe_name =
      base::SafeBaseName::Create(path);
  if (!safe_name.has_value() || safe_name->empty() ||
      safe_name->value() == base::FilePath::kCurrentDirectory) {
    return base::FilePath(kFallbackDownloadFileName);
  }
#if defined(FILE_PATH_USES_DRIVE_LETTERS)
  if (safe_name->value().size() >= 2 &&
      base::IsAsciiAlpha(safe_name->value()[0]) &&
      safe_name->value()[1] == ':') {
    return base::FilePath(kFallbackDownloadFileName);
  }
#endif
  return safe_name->path();
}

void UniquifyAwayFromEscapingLeaf(
    const CreateReservationInfo& info,
    std::optional<int> known_max_path_component_length,
    bool skip_original_name_uniquify,
    base::FilePath& target_path) {
  const base::FilePath target_dir = target_path.DirName();
  const int max_path_component_length =
      known_max_path_component_length.has_value()
          ? *known_max_path_component_length
          : base::GetMaximumPathComponentLength(target_dir);

  if (!skip_original_name_uniquify &&
      CreateUniqueFilename(max_path_component_length, info.start_time,
                           &target_path)) {
    return;
  }

  // If uniquifying the original name failed (e.g., near-limit filename on
  // desktop Linux, long extension, or exhausted numeric/timestamp suffixes),
  // fall back to a short placeholder filename in `target_dir`.
  base::FilePath placeholder = target_dir.Append(kFallbackDownloadFileName);
  if (!ArePathsEqual(target_path, placeholder)) {
    if (!IsPathInUse(placeholder) ||
        CreateUniqueFilename(max_path_component_length, info.start_time,
                             &placeholder)) {
      target_path = std::move(placeholder);
      return;
    }
  }

  // Last resort if all placeholder variants are also taken: pick a random
  // filename so callers still receive a non-empty path (required by
  // `DownloadTargetDeterminer::DoRequestConfirmation()`) that does not point
  // at the escaping symlink.
  target_path = target_dir.AppendASCII(
      "download-" + base::Uuid::GenerateRandomV4().AsLowercaseString());
}

void EnsureSafeLeafPath(const CreateReservationInfo& info,
                        ContainmentResolver& containment,
                        bool require_absolute,
                        base::FilePath& target_path) {
  if (target_path.empty() || (require_absolute && !target_path.IsAbsolute()) ||
      !base::IsLink(target_path)) {
    return;
  }
  const base::FilePath target_dir = target_path.DirName();
  bool escapes = false;
  if (ArePathsEqual(target_dir, containment.dir())) {
    escapes = DoesPathEscapeContainment(containment, target_path);
  } else {
    ContainmentResolver fallback_containment(target_dir);
    escapes = DoesPathEscapeContainment(fallback_containment, target_path);
  }
  if (escapes) {
    UniquifyAwayFromEscapingLeaf(
        info, /*known_max_path_component_length=*/std::nullopt,
        /*skip_original_name_uniquify=*/false, target_path);
  }
}

void RedirectEscapedPath(const CreateReservationInfo& info,
                         ContainmentResolver& containment,
                         base::FilePath& target_path) {
  target_path = containment.dir().Append(GetSafeBaseName(target_path));
  const bool used_fallback = !IsPathWritable(info, target_path);
  if (used_fallback) {
    DVLOG(1) << "Unable to write to path \"" << target_path.value() << "\"";
    SelectFallbackTargetPath(info, target_path);
  }
  EnsureSafeLeafPath(info, containment, /*require_absolute=*/used_fallback,
                     target_path);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Create the target directory if appropriate, verify that `target_path` can be
// written to, and resolve any conflicts if necessary by uniquifying the
// filename.
PathValidationResult ValidatePathAndResolveConflicts(
    const CreateReservationInfo& info,
    base::FilePath* target_path) {
#if BUILDFLAG(IS_ANDROID)
  MaybeCreateTargetDirectory(info, target_path->DirName());
#else
  // Enforce that the suggested path does not escape the containment directory
  // via symlink/junction traversal on desktop platforms.
  const base::FilePath& containment_dir = info.containment_directory.empty()
                                              ? info.default_download_path
                                              : info.containment_directory;
  ContainmentResolver containment(containment_dir);
  bool enforce_containment = false;
  if (base::FeatureList::IsEnabled(kEnforceDownloadPathContainment)) {
    enforce_containment =
        ShouldEnforceContainment(info, containment, *target_path);
    if (enforce_containment &&
        ((target_path->ReferencesParent() &&
          !containment.dir().ReferencesParent()) ||
         DoesPathEscapeContainment(containment, target_path->DirName()))) {
      DVLOG(1) << "Path escapes containment directory via symlink/junction \""
               << target_path->value() << "\"";
      RedirectEscapedPath(info, containment, *target_path);
      return PathValidationResult::PATH_NOT_WRITABLE;
    }
    MaybeCreateTargetDirectory(info, target_path->DirName());
  } else {
    MaybeCreateTargetDirectory(info, target_path->DirName());
    if (!info.is_transient && !info.is_forced_path &&
        !info.is_user_selected_path && !containment_dir.empty() &&
        base::PathExists(containment_dir)) {
      base::FilePath absolute_containment_dir =
          base::MakeAbsoluteFilePath(containment_dir);
      base::FilePath absolute_target_dir =
          base::MakeAbsoluteFilePath(target_path->DirName());
      if (!absolute_containment_dir.empty() && !absolute_target_dir.empty() &&
          absolute_target_dir != absolute_containment_dir &&
          !absolute_containment_dir.IsParent(absolute_target_dir)) {
        DVLOG(1) << "Path escapes containment directory via symlink/junction \""
                 << target_path->value() << "\"";
        *target_path = containment_dir.Append(target_path->BaseName());
        if (!IsPathWritable(info, *target_path)) {
          SelectFallbackTargetPath(info, *target_path);
        }
        return PathValidationResult::PATH_NOT_WRITABLE;
      }
    }
  }
#endif

  // Check writability of the suggested path. If we can't write to it, use
  // |default_download_path| if it is not empty or |fallback_directory|.
  // We'll prompt them in this case. No further amendments are made to the
  // filename since the user is going to be prompted.
  if (!IsPathWritable(info, *target_path)) {
    DVLOG(1) << "Unable to write to path \"" << target_path->value() << "\"";
    SelectFallbackTargetPath(info, *target_path);
#if !BUILDFLAG(IS_ANDROID)
    if (enforce_containment) {
      EnsureSafeLeafPath(info, containment, /*require_absolute=*/true,
                         *target_path);
    }
#endif
    return PathValidationResult::PATH_NOT_WRITABLE;
  }

  int max_path_component_length =
      base::GetMaximumPathComponentLength(target_path->DirName());
  // Check the limit of file name length if it could be obtained. When the
  // suggested name exceeds the limit, truncate or prompt the user.
  if (max_path_component_length != -1) {
#if BUILDFLAG(IS_WIN)
    int limit = max_path_component_length -
                std::max(kIntermediateNameSuffixLength, kZoneIdentifierLength);
#else
    int limit = max_path_component_length - kIntermediateNameSuffixLength;
#endif  // BUILDFLAG(IS_WIN)
    if (limit <= 0 ||
        !filename_generation::TruncateFilename(target_path, limit))
      return PathValidationResult::NAME_TOO_LONG;
  }

  // Disallow downloading a file onto itself. Assume that downloading a file
  // onto another file that differs only by case is not enough of a legitimate
  // edge case to justify determining the case sensitivity of the underlying
  // filesystem.
  if (base::FilePath::CompareEqualIgnoreCase(target_path->value(),
                                             info.source_path.value())) {
    return PathValidationResult::SAME_AS_SOURCE;
  }

  if (!IsPathInUse(*target_path))
    return PathValidationResult::SUCCESS;

  PathValidationResult result =
      ResolveReservationConflicts(info, max_path_component_length, target_path);
#if !BUILDFLAG(IS_ANDROID)
  if (enforce_containment &&
      result != PathValidationResult::SUCCESS_RESOLVED_CONFLICT &&
      base::IsLink(*target_path) &&
      DoesPathEscapeContainment(containment, *target_path)) {
    DVLOG(1) << "Target file symlink escapes containment directory \""
             << target_path->value() << "\"";
    UniquifyAwayFromEscapingLeaf(
        info, max_path_component_length,
        /*skip_original_name_uniquify=*/
        info.conflict_action == DownloadPathReservationTracker::UNIQUIFY,
        *target_path);
    return PathValidationResult::PATH_NOT_WRITABLE;
  }
#endif
  return result;
}

// Called on the task runner returned by
// DownloadPathReservationTracker::GetTaskRunner() to reserve a download path.
// This method:
// - Creates directory |default_download_path| if it doesn't exist.
// - Verifies that the parent directory of |suggested_path| exists and is
//   writeable.
// - Truncates the suggested name if it exceeds the filesystem's limit.
// - Uniquifies |suggested_path| if |should_uniquify_path| is true.
// - Schedules |callback| on the UI thread with the reserved path and a flag
//   indicating whether the returned path has been successfully verified.
// - Returns the result of creating the path reservation.
PathValidationResult CreateReservation(const CreateReservationInfo& info,
                                       base::FilePath* reserved_path) {
  // Create a reservation map if one doesn't exist. It will be automatically
  // deleted when all the reservations are revoked.
  if (g_reservation_map == nullptr) {
    g_reservation_map = new ReservationMap;
  }

  // Erase the reservation if it already exists. This can happen during
  // automatic resumption where a new target determination request may be issued
  // for a DownloadItem without an intervening transition to INTERRUPTED.
  //
  // Revoking and re-acquiring the reservation forces us to re-verify the claims
  // we are making about the path.
  g_reservation_map->erase(info.key);

  base::FilePath target_path(info.suggested_path.NormalizePathSeparators());

#if BUILDFLAG(IS_ANDROID)
  if (DownloadCollectionBridge::ShouldPublishDownload(target_path)) {
    PathValidationResult result = PathValidationResult::SUCCESS;
    // Disallow downloading a file onto itself. Assume that downloading a file
    // onto another file that differs only by case is not enough of a legitimate
    // edge case to justify determining the case sensitivity of the underlying
    // filesystem.
    if (base::FilePath::CompareEqualIgnoreCase(target_path.value(),
                                               info.source_path.value())) {
      result = PathValidationResult::SAME_AS_SOURCE;
    } else if (IsPathInUse(target_path)) {
      // If the download is written to a content URI, put file name in the
      // reservation map as content URIs will always be different.
      int max_path_component_length =
          base::GetMaximumPathComponentLength(target_path.DirName());
      result = ResolveReservationConflicts(info, max_path_component_length,
                                           &target_path);
    }
    (*g_reservation_map)[info.key] = target_path.BaseName();
    *reserved_path = target_path;
    return result;
  }
#endif

  PathValidationResult result =
      ValidatePathAndResolveConflicts(info, &target_path);
  (*g_reservation_map)[info.key] = target_path;
  *reserved_path = target_path;
  return result;
}

// Called on a background thread to update the path of the reservation
// associated with |key| to |new_path|.
void UpdateReservation(ReservationKey key, const base::FilePath& new_path) {
  DCHECK(g_reservation_map != nullptr);
  auto iter = g_reservation_map->find(key);
  if (iter != g_reservation_map->end()) {
    bool use_download_collection = false;
#if BUILDFLAG(IS_ANDROID)
    if (DownloadCollectionBridge::ShouldPublishDownload(new_path)) {
      use_download_collection = true;
      iter->second = new_path.BaseName();
    }
#endif  // BUILDFLAG(IS_ANDROID)
    if (!use_download_collection) {
      iter->second = new_path;
    }
  } else {
    // This would happen if an UpdateReservation() notification was scheduled on
    // the SequencedTaskRunner before ReserveInternal(), or after a Revoke()
    // call. Neither should happen.
    NOTREACHED();
  }
}

// Called on the FILE thread to remove the path reservation associated with
// |key|.
void RevokeReservation(ReservationKey key) {
  DCHECK(g_reservation_map != nullptr);
  DCHECK(g_reservation_map->contains(key));
  g_reservation_map->erase(key);
  if (g_reservation_map->size() == 0) {
    // No more reservations. Delete map.
    delete g_reservation_map;
    g_reservation_map = nullptr;
  }
}

void RunGetReservedPathCallback(
    DownloadPathReservationTracker::ReservedPathCallback callback,
    const base::FilePath* reserved_path,
    PathValidationResult result) {
  std::move(callback).Run(result, *reserved_path);
}

// Gets the path reserved in the global |g_reservation_map|. For content Uri,
// file name instead of file path is used.
base::FilePath GetReservationPath(DownloadItem* download_item) {
#if BUILDFLAG(IS_ANDROID)
  if (download_item->GetTargetFilePath().IsContentUri())
    return download_item->GetFileNameToReportUser();
#endif
  return download_item->GetTargetFilePath();
}

DownloadItemObserver::DownloadItemObserver(DownloadItem* download_item)
    : download_item_(download_item),
      last_target_path_(GetReservationPath(download_item)) {
  // Deregister the old observer from |download_item_| if there is one.
  DownloadItemObserver* observer = static_cast<DownloadItemObserver*>(
      download_item_->GetUserData(&kUserDataKey));
  if (observer)
    download_item_->RemoveObserver(observer);
  download_item_->AddObserver(this);
  download_item_->SetUserData(&kUserDataKey, base::WrapUnique(this));
}

DownloadItemObserver::~DownloadItemObserver() = default;

void DownloadItemObserver::OnDownloadUpdated(DownloadItem* download) {
  switch (download->GetState()) {
    case DownloadItem::IN_PROGRESS: {
      // Update the reservation.
      base::FilePath new_target_path = GetReservationPath(download);
      if (new_target_path != last_target_path_) {
        DownloadPathReservationTracker::GetTaskRunner()->PostTask(
            FROM_HERE,
            base::BindOnce(&UpdateReservation,
                           reinterpret_cast<ReservationKey>(download),
                           new_target_path));
        last_target_path_ = new_target_path;
      }
      break;
    }

    case DownloadItem::COMPLETE:
      // If the download is complete, then it has already been renamed to the
      // final name. The existence of the file on disk is sufficient to prevent
      // conflicts from now on.

    case DownloadItem::CANCELLED:
      // We no longer need the reservation if the download is being removed.

    case DownloadItem::INTERRUPTED:
      // The download filename will need to be re-generated when the download is
      // restarted. Holding on to the reservation now would prevent the name
      // from being used for a subsequent retry attempt.
      DownloadPathReservationTracker::GetTaskRunner()->PostTask(
          FROM_HERE,
          base::BindOnce(&RevokeReservation,
                         reinterpret_cast<ReservationKey>(download)));
      download->RemoveObserver(this);
      download->RemoveUserData(&kUserDataKey);
      break;

    case DownloadItem::MAX_DOWNLOAD_STATE:
      // Compiler appeasement.
      NOTREACHED();
  }
}

void DownloadItemObserver::OnDownloadDestroyed(DownloadItem* download) {
  // Items should be COMPLETE/INTERRUPTED/CANCELLED before being destroyed.
  NOTREACHED();
}

// static
const int DownloadItemObserver::kUserDataKey = 0;

}  // namespace

// static
void DownloadPathReservationTracker::GetReservedPath(
    DownloadItem* download_item,
    const base::FilePath& target_path,
    const base::FilePath& default_path,
    const base::FilePath& fallback_directory,
    bool create_directory,
    FilenameConflictAction conflict_action,
    ReservedPathCallback callback,
    const base::FilePath& containment_directory) {
  // Attach an observer to the download item so that we know when the target
  // path changes and/or the download is no longer active.
  new DownloadItemObserver(download_item);
  // DownloadItemObserver deletes itself.

  base::FilePath* reserved_path = new base::FilePath;
  base::FilePath source_path;
  if (download_item->GetURL().SchemeIsFile())
    net::FileURLToFilePath(download_item->GetURL(), &source_path);
  CreateReservationInfo info = {reinterpret_cast<ReservationKey>(download_item),
                                source_path,
                                target_path,
                                default_path,
                                download_item->GetTemporaryFilePath(),
                                containment_directory,
                                fallback_directory,
                                create_directory,
                                download_item->GetStartTime(),
                                conflict_action,
                                download_item->IsTransient(),
                                !download_item->GetForcedFilePath().empty(),
                                (download_item->GetTargetDisposition() ==
                                 DownloadItem::TARGET_DISPOSITION_PROMPT) ||
                                    (download_item->GetLastReason() !=
                                     download::DOWNLOAD_INTERRUPT_REASON_NONE)};

  GetTaskRunner()->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&CreateReservation, info, reserved_path),
      base::BindOnce(&RunGetReservedPathCallback, std::move(callback),
                     base::Owned(reserved_path)));
}

// static
bool DownloadPathReservationTracker::IsPathInUseForTesting(
    const base::FilePath& path) {
  return IsPathInUse(path);
}

// static
scoped_refptr<base::SequencedTaskRunner>
DownloadPathReservationTracker::GetTaskRunner() {
  return g_sequenced_task_runner.Get();
}

// static
void DownloadPathReservationTracker::CheckDownloadPathForExistingDownload(
    const base::FilePath& target_path,
    DownloadItem* download_item,
    CheckDownloadPathCallback callback) {
  GetTaskRunner()->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&IsAdditionalPathReserved, target_path,
                     reinterpret_cast<ReservationKey>(download_item)),
      std::move(callback));
}

}  // namespace download
