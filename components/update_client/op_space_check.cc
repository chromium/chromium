// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/op_space_check.h"

#include <stdint.h>

#include <algorithm>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/numerics/clamped_math.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/types/optional_util.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/update_client/pipeline_util.h"
#include "components/update_client/protocol_definition.h"
#include "components/update_client/protocol_parser.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/url_fetcher_downloader.h"
#include "components/update_client/utils.h"

namespace update_client {

namespace {

struct SpaceCheckResult {
  int64_t available_bytes = 0;
  int64_t required_bytes = 0;
};

struct OtherFreshEntry {
  base::FilePath path;
  int64_t bytes = 0;
  base::Time last_modified;
};

struct AppPartialCacheSummary {
  int64_t reusable_bytes = 0;
  std::vector<base::FilePath> expired_or_invalid_entries;
  std::vector<OtherFreshEntry> other_fresh_entries;
  int64_t other_fresh_bytes = 0;
};

struct ReclaimContext {
  base::FilePath partial_root;
  base::FilePath app_dir;
  int64_t cache_available_bytes = 0;
  std::optional<bool> same_volume;
};

int64_t CalculateRequiredDiskSpace(const ProtocolParser::Pipeline& pipeline) {
  int64_t download_size = 0;
  int64_t expected_crx_size = 0;
  for (const ProtocolParser::Operation& op : pipeline.operations) {
    if (op.type == "download") {
      download_size += op.size;
    } else if (op.type == "crx3") {
      expected_crx_size += op.size;
    }
  }

  // Always require space for the downloaded content and the extracted CRX
  // contents (estimated as the size of the CRX itself). For differential
  // updates, also require space for the reconstructed CRX.
  return download_size + expected_crx_size +
         (download_size != expected_crx_size ? expected_crx_size : 0);
}

// Collects valid 64-hex download output hashes in `pipeline` mapped to their
// total download size. `download_cache_root` may be null; returns an empty map
// if `download_cache_root` is null or empty, or if `id` is empty.
base::flat_map<base::FilePath::StringType, int64_t> CollectDownloadTargets(
    const ProtocolParser::Pipeline& pipeline,
    const base::FilePath* download_cache_root,
    const std::string& id) {
  base::flat_map<base::FilePath::StringType, int64_t> targets;
  if (!download_cache_root || download_cache_root->empty() || id.empty()) {
    return targets;
  }
  for (const ProtocolParser::Operation& op : pipeline.operations) {
    if (op.type == "download" && op.size > 0) {
      const base::FilePath hash_dir =
          GetPartialDownloadDir(*download_cache_root, id, op.sha256_out);
      if (!hash_dir.empty()) {
        const base::FilePath::StringType key = hash_dir.BaseName().value();
        targets[key] = base::ClampAdd(targets[key], op.size);
      }
    }
  }
  return targets;
}

// Returns the set of download hashes that space cleanup must keep intact.
base::flat_set<base::FilePath::StringType> CollectProtectedHashes(
    const base::flat_map<base::FilePath::StringType, int64_t>& download_targets,
    const std::vector<std::string>& protected_download_hashes,
    const base::FilePath& download_cache_root,
    const std::string& id) {
  std::vector<base::FilePath::StringType> keys;
  keys.reserve(download_targets.size() + protected_download_hashes.size());
  for (const auto& [key, _] : download_targets) {
    keys.push_back(key);
  }
  for (const std::string& hash : protected_download_hashes) {
    const base::FilePath hash_dir =
        GetPartialDownloadDir(download_cache_root, id, hash);
    if (!hash_dir.empty()) {
      keys.push_back(hash_dir.BaseName().value());
    }
  }
  return base::flat_set<base::FilePath::StringType>(std::move(keys));
}

// Classifies a partial cache entry under an app directory and updates
// `summary` with reusable bytes, expired/invalid entries, or unprotected
// other-hash entries.
void ClassifyAppPartialEntry(
    const base::FilePath& entry,
    bool is_directory,
    const base::flat_map<base::FilePath::StringType, int64_t>& download_targets,
    const base::flat_set<base::FilePath::StringType>& protected_hashes,
    base::Time cutoff,
    AppPartialCacheSummary& summary) {
  if (base::IsLink(entry) || !is_directory) {
    summary.expired_or_invalid_entries.push_back(entry);
    return;
  }
  const base::FilePath part_file = entry.Append(kPartialPayloadFileName);
  if (base::IsLink(part_file)) {
    summary.expired_or_invalid_entries.push_back(entry);
    return;
  }
  const base::FilePath::StringType entry_name = entry.BaseName().value();
  if (base::File::Info info; base::GetFileInfo(part_file, &info)) {
    if (info.is_directory || info.last_modified < cutoff) {
      summary.expired_or_invalid_entries.push_back(entry);
    } else if (auto it = download_targets.find(entry_name);
               it != download_targets.end()) {
      if (info.size > 0) {
        summary.reusable_bytes = base::ClampAdd(
            summary.reusable_bytes, std::min(info.size, it->second));
      }
    } else if (!protected_hashes.contains(entry_name) && info.size > 0) {
      summary.other_fresh_entries.push_back(
          {.path = entry,
           .bytes = info.size,
           .last_modified = info.last_modified});
      summary.other_fresh_bytes =
          base::ClampAdd(summary.other_fresh_bytes, info.size);
    }
    return;
  }
  if (base::File::Info dir_info;
      !base::GetFileInfo(entry, &dir_info) || dir_info.last_modified < cutoff) {
    summary.expired_or_invalid_entries.push_back(entry);
  }
}

// Enumerates and classifies all partial cache entries in `app_dir` relative to
// `cutoff`.
AppPartialCacheSummary InspectAppPartialCache(
    const base::FilePath& app_dir,
    const base::flat_map<base::FilePath::StringType, int64_t>& download_targets,
    const base::flat_set<base::FilePath::StringType>& protected_hashes,
    base::Time cutoff) {
  AppPartialCacheSummary summary;
  constexpr int kPartialEntryEnumTypes = base::FileEnumerator::FILES |
                                         base::FileEnumerator::DIRECTORIES
#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
                                         | base::FileEnumerator::SHOW_SYM_LINKS
#endif
      ;
  base::FileEnumerator entry_enum(app_dir, /*recursive=*/false,
                                  kPartialEntryEnumTypes);
  for (base::FilePath entry = entry_enum.Next(); !entry.empty();
       entry = entry_enum.Next()) {
    ClassifyAppPartialEntry(entry, entry_enum.GetInfo().IsDirectory(),
                            download_targets, protected_hashes, cutoff,
                            summary);
  }
  return summary;
}

// Selects the oldest positive-byte entries whose combined size reaches
// `remaining_gap`.
std::vector<base::FilePath> SelectOldestEntriesForGap(
    std::vector<OtherFreshEntry> entries,
    int64_t remaining_gap) {
  std::sort(entries.begin(), entries.end(),
            [](const OtherFreshEntry& a, const OtherFreshEntry& b) {
              return std::tie(a.last_modified, a.path) <
                     std::tie(b.last_modified, b.path);
            });
  std::vector<base::FilePath> selected;
  int64_t selected_bytes = 0;
  for (OtherFreshEntry& entry : entries) {
    if (entry.bytes <= 0) {
      continue;
    }
    selected_bytes = base::ClampAdd(selected_bytes, entry.bytes);
    selected.push_back(std::move(entry.path));
    if (selected_bytes >= remaining_gap) {
      break;
    }
  }
  return selected;
}

// Deletes each symlink or directory entry in `entries`.
void DeletePartialEntries(const std::vector<base::FilePath>& entries) {
  for (const base::FilePath& entry : entries) {
    const bool deleted = base::IsLink(entry)
                             ? base::DeleteFile(entry)
                             : base::DeletePathRecursively(entry);
    if (!deleted) {
      VLOG(1) << "Failed to delete partial cache entry: " << entry;
    }
  }
}

// Deletes `entries` and remeasures free space on `temp_dir` and `partial_root`,
// returning `std::nullopt` if either measurement fails.
std::optional<std::pair<int64_t, int64_t>> DeleteAndRemeasure(
    const std::vector<base::FilePath>& entries,
    const base::RepeatingCallback<int64_t(const base::FilePath&)>&
        get_available_space,
    const base::FilePath& temp_dir,
    const base::FilePath& partial_root) {
  DeletePartialEntries(entries);
  const int64_t post_cache = get_available_space.Run(partial_root);
  if (post_cache < 0) {
    return std::nullopt;
  }
  const int64_t post_temp = get_available_space.Run(temp_dir);
  if (post_temp < 0) {
    return std::nullopt;
  }
  return std::pair{post_temp, post_cache};
}

// Validates the partial cache directories and measures initial cache free space
// and temp-to-cache volume identity.
std::optional<ReclaimContext> ResolveReclaimContext(
    const base::RepeatingCallback<int64_t(const base::FilePath&)>&
        get_available_space,
    const base::RepeatingCallback<std::optional<bool>(const base::FilePath&,
                                                      const base::FilePath&)>&
        are_same_volume,
    const base::FilePath& temp_dir,
    const base::FilePath& download_cache_root,
    const std::string& id) {
  const base::FilePath partial_root =
      download_cache_root.AppendUTF8(kUrlFetcherPartialDir);
  if (base::IsLink(partial_root) || !base::DirectoryExists(partial_root)) {
    return std::nullopt;
  }

  const int64_t cache_available_bytes = get_available_space.Run(partial_root);
  if (cache_available_bytes < 0) {
    return std::nullopt;
  }

  const base::FilePath app_dir =
      GetPartialDownloadAppDir(download_cache_root, id);
  if (app_dir.empty() || base::IsLink(app_dir) ||
      !base::DirectoryExists(app_dir)) {
    return std::nullopt;
  }
  return ReclaimContext{
      .partial_root = partial_root,
      .app_dir = app_dir,
      .cache_available_bytes = cache_available_bytes,
      .same_volume = are_same_volume.Run(temp_dir, partial_root)};
}

// Deletes oldest unprotected other-hash entries when doing so can cover the
// shortfall on the affected volume(s).
SpaceCheckResult ReclaimOtherHashEntries(
    const base::RepeatingCallback<int64_t(const base::FilePath&)>&
        get_available_space,
    const base::FilePath& temp_dir,
    const base::FilePath& partial_root,
    const std::string& id,
    AppPartialCacheSummary summary,
    std::optional<bool> same_volume,
    int64_t available_bytes,
    int64_t cache_available_bytes,
    int64_t effective_required_bytes) {
  // Deleting cache entries adds space on the temp volume only if both
  // directories are on the same volume.
  const bool temp_short = available_bytes < effective_required_bytes;
  if (temp_short && !same_volume.value_or(false)) {
    return {.available_bytes = std::min(available_bytes, cache_available_bytes),
            .required_bytes = effective_required_bytes};
  }
  const int64_t remaining_gap =
      effective_required_bytes -
      (temp_short ? std::min(available_bytes, cache_available_bytes)
                  : cache_available_bytes);
  if (remaining_gap > 0 && !summary.other_fresh_entries.empty() &&
      summary.other_fresh_bytes >= remaining_gap) {
    const std::vector<base::FilePath> entries_to_delete =
        SelectOldestEntriesForGap(std::move(summary.other_fresh_entries),
                                  remaining_gap);
    if (!entries_to_delete.empty()) {
      VLOG(1) << "Still insufficient disk space ("
              << std::min(available_bytes, cache_available_bytes) << " < "
              << effective_required_bytes
              << "); deleting older partial downloads for " << id;
      std::optional<std::pair<int64_t, int64_t>> post = DeleteAndRemeasure(
          entries_to_delete, get_available_space, temp_dir, partial_root);
      if (!post) {
        return {.available_bytes = -1,
                .required_bytes = effective_required_bytes};
      }
      const auto [post_temp, post_cache] = *post;
      return {.available_bytes = std::min(post_temp, post_cache),
              .required_bytes = effective_required_bytes};
    }
  }
  return {.available_bytes = std::min(available_bytes, cache_available_bytes),
          .required_bytes = effective_required_bytes};
}

// Deletes expired or invalid entries for `id` first, then falls back to
// `ReclaimOtherHashEntries()` if space is still short.
SpaceCheckResult ReclaimAppPartialSpace(
    const base::RepeatingCallback<int64_t(const base::FilePath&)>&
        get_available_space,
    const base::FilePath& temp_dir,
    const ReclaimContext& context,
    const std::string& id,
    AppPartialCacheSummary summary,
    int64_t available_bytes,
    int64_t effective_required_bytes) {
  int64_t cache_available_bytes = context.cache_available_bytes;
  std::optional<bool> same_volume = context.same_volume;
  if (!summary.expired_or_invalid_entries.empty()) {
    // Delete expired or invalid entries for `id` first, so fresh sibling
    // downloads remain intact if that frees enough space.
    VLOG(1) << "Insufficient disk space ("
            << std::min(available_bytes, cache_available_bytes) << " < "
            << effective_required_bytes
            << "); deleting expired partial downloads for " << id;
    std::optional<std::pair<int64_t, int64_t>> post =
        DeleteAndRemeasure(summary.expired_or_invalid_entries,
                           get_available_space, temp_dir, context.partial_root);
    if (!post) {
      return {.available_bytes = -1,
              .required_bytes = effective_required_bytes};
    }
    const auto [post_temp, post_cache] = *post;
    if (post_temp >= effective_required_bytes &&
        post_cache >= effective_required_bytes) {
      return {.available_bytes = std::min(post_temp, post_cache),
              .required_bytes = effective_required_bytes};
    }
    if (post_cache > cache_available_bytes && post_temp <= available_bytes) {
      same_volume = false;
    } else if (!same_volume.has_value() && post_cache > cache_available_bytes &&
               post_temp > available_bytes) {
      same_volume = true;
    }
    available_bytes = post_temp;
    cache_available_bytes = post_cache;
  }

  return ReclaimOtherHashEntries(
      get_available_space, temp_dir, context.partial_root, id,
      std::move(summary), same_volume, available_bytes, cache_available_bytes,
      effective_required_bytes);
}

// Runs the disk space check on a blocking sequence and reclaims partial
// downloads when space is insufficient.
SpaceCheckResult CheckAndReclaimDiskSpace(
    base::RepeatingCallback<int64_t(const base::FilePath&)> get_available_space,
    base::RepeatingCallback<std::optional<bool>(const base::FilePath&,
                                                const base::FilePath&)>
        are_same_volume,
    int64_t required_bytes,
    base::flat_map<base::FilePath::StringType, int64_t> download_targets,
    std::vector<std::string> protected_download_hashes,
    std::optional<base::FilePath> download_cache_root,
    const std::string& id) {
  std::optional<base::FilePath> temp_dir = GetTempDirectory();
  if (!temp_dir) {
    return {.available_bytes = 0, .required_bytes = required_bytes};
  }
  const int64_t available_bytes = get_available_space.Run(*temp_dir);
  // TODO(crbug.com/584520346): Check and reclaim on `download_cache_root` when
  // it resides on a separate volume that has less than `required_bytes` free
  // while `temp_dir` has enough space.
  if (available_bytes < 0 || available_bytes >= required_bytes ||
      !download_cache_root || download_cache_root->empty() || id.empty()) {
    return {.available_bytes = available_bytes,
            .required_bytes = required_bytes};
  }

  const std::optional<ReclaimContext> context =
      ResolveReclaimContext(get_available_space, are_same_volume, *temp_dir,
                            *download_cache_root, id);
  if (!context) {
    return {.available_bytes = available_bytes,
            .required_bytes = required_bytes};
  }

  const base::flat_set<base::FilePath::StringType> protected_hashes =
      CollectProtectedHashes(download_targets, protected_download_hashes,
                             *download_cache_root, id);
  AppPartialCacheSummary summary = InspectAppPartialCache(
      context->app_dir, download_targets, protected_hashes,
      base::Time::Now() - kPartialDownloadTtl);
  const int64_t effective_required_bytes =
      required_bytes - std::min(summary.reusable_bytes, required_bytes);
  // Deleting cache entries can't help if the cache volume already has room:
  // either both volumes fit, or the temp volume is short on its own.
  if (context->cache_available_bytes >= effective_required_bytes) {
    return {.available_bytes = available_bytes,
            .required_bytes = effective_required_bytes};
  }

  return ReclaimAppPartialSpace(get_available_space, *temp_dir, *context, id,
                                std::move(summary), available_bytes,
                                effective_required_bytes);
}

}  // namespace

base::OnceClosure SpaceCheckOperation(
    const ProtocolParser::Pipeline& pipeline,
    base::RepeatingCallback<int64_t(const base::FilePath&)> get_available_space,
    base::RepeatingCallback<std::optional<bool>(const base::FilePath&,
                                                const base::FilePath&)>
        are_same_volume,
    base::RepeatingCallback<void(base::DictValue)> event_adder,
    const std::string& id,
    std::optional<base::FilePath> download_cache_root,
    std::vector<std::string> protected_download_hashes,
    const base::FilePath& path,
    base::OnceCallback<void(base::expected<base::FilePath, CategorizedError>)>
        callback) {
  base::flat_map<base::FilePath::StringType, int64_t> download_targets;
  if (base::FeatureList::IsEnabled(kUrlFetcherPartialDownloadResume)) {
    download_targets = CollectDownloadTargets(
        pipeline, base::OptionalToPtr(download_cache_root), id);
  } else {
    protected_download_hashes.clear();
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
      base::BindOnce(&CheckAndReclaimDiskSpace, get_available_space,
                     are_same_volume, CalculateRequiredDiskSpace(pipeline),
                     std::move(download_targets),
                     std::move(protected_download_hashes),
                     std::move(download_cache_root), id),
      base::BindOnce(
          [](base::RepeatingCallback<void(base::DictValue)> event_adder,
             base::OnceCallback<void(
                 base::expected<base::FilePath, CategorizedError>)> callback,
             const base::FilePath& path, SpaceCheckResult result) {
            if (result.available_bytes < result.required_bytes) {
              VLOG(1) << "available_bytes: " << result.available_bytes
                      << ", required_bytes: " << result.required_bytes;
              event_adder.Run(MakeSimpleOperationEvent(
                  CategorizedError({.category = ErrorCategory::kDownload,
                                    .code = static_cast<int>(
                                        CrxDownloaderError::DISK_FULL)}),
                  protocol_request::kEventDownload));
              base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                  FROM_HERE,
                  base::BindOnce(std::move(callback),
                                 base::unexpected<CategorizedError>(
                                     {.category = ErrorCategory::kDownload,
                                      .code = static_cast<int>(
                                          CrxDownloaderError::DISK_FULL)})));
              return;
            }
            base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE, base::BindOnce(std::move(callback), path));
          },
          event_adder, std::move(callback), path));
  // This operation does not support cancellation.
  return base::DoNothing();
}

}  // namespace update_client
