// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/safe_browsing/extension_telemetry/extension_telemetry_file_processor.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/fixed_flat_map.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/sequence_checker.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/values.h"
#include "crypto/hash.h"

namespace safe_browsing {

namespace {
// Max number of files to process per extension.
constexpr size_t kMaxFilesToProcess = 50;

// Max file size to process - 100KB.
constexpr int64_t kMaxFileSizeBytes = 100 * 1024;

// Max number of files to read per extension.
constexpr int64_t kMaxFilesToRead = 1000;

constexpr base::FilePath::CharType kManifestFilePath[] =
    FILE_PATH_LITERAL("manifest.json");
constexpr base::FilePath::CharType kJSFileSuffix[] = FILE_PATH_LITERAL(".js");
constexpr base::FilePath::CharType kHTMLFileSuffix[] =
    FILE_PATH_LITERAL(".html");
constexpr base::FilePath::CharType kCSSFileSuffix[] = FILE_PATH_LITERAL(".css");

constexpr auto kFileTypePriorityMap =
    base::MakeFixedFlatMap<base::FilePath::StringViewType, int>(
        {{kJSFileSuffix, 3}, {kHTMLFileSuffix, 2}, {kCSSFileSuffix, 1}});

// Returns the processing priority for `file_path`'s extension, or 0 if not
// applicable.
int GetFileTypePriority(const base::FilePath& file_path) {
  auto it =
      kFileTypePriorityMap.find(base::ToLowerASCII(file_path.FinalExtension()));
  return it != kFileTypePriorityMap.end() ? it->second : 0;
}

struct PrioritizedFilePath {
  int priority;
  base::FilePath path;
};

struct HashedFile {
  std::string key;
  std::string hash;
  size_t size;
};

// Sorts `prioritized_files` by descending priority, then lexicographically
// by path, and returns the extracted file paths.
std::vector<base::FilePath> SortAndExtractPaths(
    std::vector<PrioritizedFilePath> prioritized_files) {
  std::ranges::sort(prioritized_files, [](const PrioritizedFilePath& a,
                                          const PrioritizedFilePath& b) {
    if (a.priority != b.priority) {
      return a.priority > b.priority;
    }
    return a.path < b.path;
  });

  std::vector<base::FilePath> file_paths;
  file_paths.reserve(prioritized_files.size());
  for (auto& entry : prioritized_files) {
    file_paths.push_back(std::move(entry.path));
  }
  return file_paths;
}

// Validates the relative UTF-8 path, reads up to `max_file_size` bytes, and
// returns the hex-encoded SHA-256 hash of `full_path`, or std::nullopt if
// the path is invalid or the file is empty, oversized, or unreadable.
std::optional<HashedFile> HashExtensionFile(const base::FilePath& root_dir,
                                            const base::FilePath& full_path,
                                            size_t max_file_size) {
  // Use relative path as key since file names can repeat. Validate the key
  // before reading the file to avoid wasted I/O on invalid paths.
  base::FilePath relative_path;
  if (!root_dir.AppendRelativePath(full_path, &relative_path)) {
    return std::nullopt;
  }
  std::string key = relative_path.NormalizePathSeparatorsTo('/').AsUTF8Unsafe();
  if (key.empty() || !base::IsStringUTF8AllowingNoncharacters(key)) {
    return std::nullopt;
  }

  std::string file_contents;
  if (!base::ReadFileToStringWithMaxSize(full_path, &file_contents,
                                         max_file_size) ||
      file_contents.empty()) {
    return std::nullopt;
  }

  return HashedFile{
      .key = std::move(key),
      .hash = base::HexEncode(crypto::hash::Sha256(file_contents)),
      .size = file_contents.size()};
}

void RecordLargestFileSizeObserved(int size) {
  base::UmaHistogramCounts1M(
      "SafeBrowsing.ExtensionTelemetry.FileData.LargestFileSizeObserved", size);
}

void RecordNumFilesFound(int count) {
  base::UmaHistogramCounts1000(
      "SafeBrowsing.ExtensionTelemetry.FileData.NumFilesFound", count);
}

void RecordNumFilesOverProcessingLimit(int count) {
  base::UmaHistogramCounts1000(
      "SafeBrowsing.ExtensionTelemetry.FileData.NumFilesOverProcessingLimit",
      count);
}

void RecordNumFilesOverSizeLimit(int count) {
  base::UmaHistogramCounts1000(
      "SafeBrowsing.ExtensionTelemetry.FileData.NumFilesOverSizeLimit", count);
}

void RecordNumFilesProcessed(int count) {
  base::UmaHistogramCounts1000(
      "SafeBrowsing.ExtensionTelemetry.FileData.NumFilesProcessed", count);
}

void RecordProcessedFileSize(int size) {
  base::UmaHistogramCounts1M(
      "SafeBrowsing.ExtensionTelemetry.FileData.ProcessedFileSize", size);
}

void RecordValidExtension(bool valid) {
  base::UmaHistogramBoolean(
      "SafeBrowsing.ExtensionTelemetry.FileData.ValidExtension", valid);
}
}  // namespace

ExtensionTelemetryFileProcessor::~ExtensionTelemetryFileProcessor() = default;

ExtensionTelemetryFileProcessor::ExtensionTelemetryFileProcessor()
    : max_files_to_process_(kMaxFilesToProcess),
      max_file_size_(kMaxFileSizeBytes),
      max_files_to_read_(kMaxFilesToRead) {}

base::DictValue ExtensionTelemetryFileProcessor::ProcessExtension(
    const base::FilePath& root_dir) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (root_dir.empty()) {
    RecordValidExtension(false);
    return base::DictValue();
  }

  // Check if Manifest.json file is valid. If invalid, record in histogram and
  // do not need to process any further.
  base::FilePath manifest_path = root_dir.Append(kManifestFilePath);
  std::string manifest_contents;
  if (!base::ReadFileToStringWithMaxSize(manifest_path, &manifest_contents,
                                         kMaxManifestFileSizeBytes) ||
      manifest_contents.empty() ||
      !base::IsStringUTF8AllowingNoncharacters(manifest_contents)) {
    RecordValidExtension(false);
    return base::DictValue();
  }

  // Gather all installed extension files, filter and sort by types.
  std::vector<base::FilePath> installed_files = RetrieveFilePaths(root_dir);
  // Record +1 for Manifest.json file.
  RecordNumFilesFound(installed_files.size() + 1);

  // Compute hashes of files until `max_files_to_process_` limit is reached.
  base::DictValue extension_data = ComputeHashes(root_dir, installed_files);
  extension_data.Set(manifest_path.BaseName().AsUTF8Unsafe(),
                     std::move(manifest_contents));

  RecordNumFilesProcessed(extension_data.size());
  RecordValidExtension(true);
  return extension_data;
}

std::vector<base::FilePath> ExtensionTelemetryFileProcessor::RetrieveFilePaths(
    const base::FilePath& root_dir) const {
  base::FileEnumerator enumerator(root_dir, /*recursive=*/true,
                                  base::FileEnumerator::FILES);
  int64_t exceeded_file_size_counter = 0;
  int64_t largest_file_size = 0;
  std::vector<PrioritizedFilePath> prioritized_files;

  // Find all file paths within extension directory and add them to a list.
  for (int64_t read_counter = 0; read_counter < max_files_to_read_;
       read_counter++) {
    base::FilePath full_path = enumerator.Next();
    if (full_path.empty()) {
      break;
    }

    // Skip non-applicable type files.
    const int priority = GetFileTypePriority(full_path);
    if (priority == 0) {
      continue;
    }

    // Skip invalid and empty files.
    std::optional<int64_t> file_size = base::GetFileSize(full_path);
    if (!file_size.has_value() || file_size.value() <= 0) {
      continue;
    }

    // Record largest file size observed.
    largest_file_size = std::max(largest_file_size, file_size.value());

    // Add file for processing if within size limit, otherwise, skip and record.
    if (file_size.value() <= max_file_size_) {
      prioritized_files.push_back({priority, std::move(full_path)});
    } else {
      exceeded_file_size_counter++;
    }
  }

  RecordLargestFileSizeObserved(base::saturated_cast<int>(largest_file_size));
  RecordNumFilesOverSizeLimit(exceeded_file_size_counter);
  return SortAndExtractPaths(std::move(prioritized_files));
}

base::DictValue ExtensionTelemetryFileProcessor::ComputeHashes(
    const base::FilePath& root_dir,
    const std::vector<base::FilePath>& file_paths) const {
  base::DictValue extension_data;
  const size_t max_file_size = base::saturated_cast<size_t>(max_file_size_);
  size_t num_files_over_limit = 0;

  for (size_t i = 0; i < file_paths.size(); ++i) {
    if (extension_data.size() >= max_files_to_process_) {
      num_files_over_limit = file_paths.size() - i;
      break;
    }

    std::optional<HashedFile> hashed_file =
        HashExtensionFile(root_dir, file_paths[i], max_file_size);
    if (!hashed_file.has_value()) {
      continue;
    }

    extension_data.Set(hashed_file->key, std::move(hashed_file->hash));
    RecordProcessedFileSize(hashed_file->size);
  }

  RecordNumFilesOverProcessingLimit(num_files_over_limit);
  return extension_data;
}

void ExtensionTelemetryFileProcessor::SetMaxFilesToProcessForTest(
    size_t max_files_to_process) {
  max_files_to_process_ = max_files_to_process;
}

void ExtensionTelemetryFileProcessor::SetMaxFileSizeBytesForTest(
    int64_t max_file_size) {
  max_file_size_ = max_file_size;
}

void ExtensionTelemetryFileProcessor::SetMaxFilesToReadForTest(
    int64_t max_files_to_read) {
  max_files_to_read_ = max_files_to_read;
}

}  // namespace safe_browsing
