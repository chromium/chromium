// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/support_tool/updater_data_collector.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/support_tool/data_collector.h"
#include "chrome/browser/support_tool/data_collector_utils.h"
#include "chrome/updater/updater_scope.h"
#include "components/feedback/redaction_tool/pii_types.h"
#include "components/feedback/redaction_tool/redaction_tool.h"

namespace {

constexpr auto kUpdaterScopes = {updater::UpdaterScope::kSystem,
                                 updater::UpdaterScope::kUser};

// Cap per-file reads to avoid unbounded memory use.
constexpr size_t kMaxUpdaterFileSize = 64 * 1024 * 1024;

constexpr std::string_view GetScopeName(updater::UpdaterScope scope) {
  return scope == updater::UpdaterScope::kSystem ? "system" : "user";
}

// Returns whether a file captured by this collector can be redacted. JSON files
// are not redacted as they must remain machine-readable (e.g. to be able to be
// loaded by tools such as chrome://updater).
bool IsRedactable(const base::FilePath& filename) {
  return !filename.AsUTF8Unsafe().contains(".json");
}

SupportToolError MakeError(std::string_view prefix,
                           const base::FilePath& path) {
  return SupportToolError(SupportToolErrorCode::kDataCollectorError,
                          base::StrCat({prefix, path.AsUTF8Unsafe()}));
}

// Returns std::nullopt if `src_path` does not exist.
base::expected<std::optional<std::string>, SupportToolError>
ReadSingleUpdaterFile(const base::FilePath& src_path) {
  if (base::IsLink(src_path)) {
    return base::unexpected(MakeError("Failed to open ", src_path));
  }
  constexpr uint32_t kOpenFlags = base::File::FLAG_OPEN | base::File::FLAG_READ
#if BUILDFLAG(IS_WIN)
                                  | base::File::FLAG_WIN_SHARE_DELETE
#elif BUILDFLAG(IS_POSIX)
                                  | base::File::FLAG_NO_FOLLOW
#endif
      ;
  base::File file(src_path, kOpenFlags);
  if (!file.IsValid()) {
    if (file.error_details() == base::File::FILE_ERROR_NOT_FOUND) {
      return std::nullopt;
    }
    return base::unexpected(MakeError("Failed to open ", src_path));
  }
  base::File::Info info;
  if (!file.GetInfo(&info) || info.is_directory) {
    return base::unexpected(MakeError("Failed to read ", src_path));
  }
  base::ScopedFILE stream(base::FileToFILE(std::move(file), "rb"));
  std::string contents;
  if (!stream || !base::ReadStreamToStringWithMaxSize(
                     stream.get(), kMaxUpdaterFileSize, &contents)) {
    return base::unexpected(MakeError("Failed to read ", src_path));
  }
  return contents;
}

// Reads all files of interest from the updater install directories into a map
// keyed by their path relative to the exported `updater` directory.
base::expected<UpdaterDataCollector::CollectedFiles, SupportToolError>
ReadInstallFiles(const base::FilePath& system_install_dir,
                 const base::FilePath& user_install_dir) {
  static constexpr std::initializer_list<base::FilePath::StringViewType>
      kFileNames = {
          FILE_PATH_LITERAL("updater.log"),
          FILE_PATH_LITERAL("updater.log.old"),
          FILE_PATH_LITERAL("updater_history.jsonl"),
          FILE_PATH_LITERAL("updater_history.jsonl.old"),
          FILE_PATH_LITERAL("prefs.json"),
      };

  UpdaterDataCollector::CollectedFiles result;
  for (updater::UpdaterScope scope : kUpdaterScopes) {
    const base::FilePath& install_dir = scope == updater::UpdaterScope::kSystem
                                            ? system_install_dir
                                            : user_install_dir;
    if (base::IsLink(install_dir.StripTrailingSeparators())) {
      return base::unexpected(MakeError("Failed to open ", install_dir));
    }
    const base::FilePath scope_subdir =
        base::FilePath().AppendASCII(GetScopeName(scope));
    for (const base::FilePath::StringViewType filename : kFileNames) {
      base::expected<std::optional<std::string>, SupportToolError> contents =
          ReadSingleUpdaterFile(install_dir.Append(filename));
      if (!contents.has_value()) {
        return base::unexpected(std::move(contents).error());
      }
      if (contents->has_value()) {
        result.emplace(scope_subdir.Append(filename), std::move(**contents));
      }
    }
  }
  return result;
}

std::pair<UpdaterDataCollector::CollectedFiles, PIIMap> DetectPIIInFiles(
    scoped_refptr<redaction::RedactionToolContainer> redaction_tool_container,
    UpdaterDataCollector::CollectedFiles files) {
  redaction::RedactionTool* redaction_tool = redaction_tool_container->Get();
  PIIMap detected_pii;
  for (const auto& [path, contents] : files) {
    if (IsRedactable(path.BaseName())) {
      MergePIIMaps(detected_pii, redaction_tool->Detect(contents));
    }
  }
  return {std::move(files), std::move(detected_pii)};
}

UpdaterDataCollector::CollectedFiles RedactFiles(
    scoped_refptr<redaction::RedactionToolContainer> redaction_tool_container,
    redaction::PIITypeSet pii_types_to_keep,
    UpdaterDataCollector::CollectedFiles files) {
  redaction::RedactionTool* redaction_tool = redaction_tool_container->Get();
  for (auto& [path, contents] : files) {
    if (IsRedactable(path.BaseName())) {
      contents =
          redaction_tool->RedactAndKeepSelected(contents, pii_types_to_keep);
    }
  }
  return files;
}

std::optional<SupportToolError> WriteOutputFiles(
    base::FilePath target_directory,
    UpdaterDataCollector::CollectedFiles files) {
  const base::FilePath updater_subdir(FILE_PATH_LITERAL("updater"));
  for (updater::UpdaterScope scope : kUpdaterScopes) {
    const base::FilePath scope_subdir =
        updater_subdir.AppendASCII(GetScopeName(scope));
    if (!support_tool::CreateSubdirectoryNoFollow(target_directory,
                                                  scope_subdir)) {
      return MakeError("Failed to create directory ",
                       target_directory.Append(scope_subdir));
    }
  }
  for (const auto& [path, contents] : files) {
    const base::FilePath relative_path = updater_subdir.Append(path);
    if (!support_tool::WriteNewFileUnderDirectory(target_directory,
                                                  relative_path, contents)) {
      return MakeError("Failed to write to ",
                       target_directory.Append(relative_path));
    }
  }
  return std::nullopt;
}

}  // namespace

UpdaterDataCollector::UpdaterDataCollector(
    std::optional<base::FilePath> user_install_dir,
    std::optional<base::FilePath> system_install_dir)
    : user_install_dir_(user_install_dir),
      system_install_dir_(system_install_dir) {}

UpdaterDataCollector::~UpdaterDataCollector() = default;

std::string UpdaterDataCollector::GetName() const {
  return "Updater Data Collector";
}

std::string UpdaterDataCollector::GetDescription() const {
  return "Collects diagnostic data for Chrome's auto-updater.";
}

const PIIMap& UpdaterDataCollector::GetDetectedPII() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return pii_map_;
}

// Collect pipeline: ThreadPool (read files) -> redaction runner (detect PII) ->
// caller sequence (store results).
void UpdaterDataCollector::CollectDataAndDetectPII(
    DataCollectorDoneCallback on_data_collected_callback,
    scoped_refptr<base::SequencedTaskRunner> task_runner_for_redaction_tool,
    scoped_refptr<redaction::RedactionToolContainer> redaction_tool_container) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  collected_files_.reset();
  pii_map_.clear();

  if (!system_install_dir_ || !user_install_dir_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &UpdaterDataCollector::RunDoneCallback,
            weak_ptr_factory_.GetWeakPtr(),
            std::move(on_data_collected_callback),
            SupportToolError(SupportToolErrorCode::kDataCollectorError,
                             "Failed to determine updater install directory")));
    return;
  }

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(&ReadInstallFiles, *system_install_dir_,
                     *user_install_dir_),
      base::BindOnce(&UpdaterDataCollector::OnFilesRead,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(on_data_collected_callback),
                     std::move(task_runner_for_redaction_tool),
                     std::move(redaction_tool_container)));
}

void UpdaterDataCollector::OnFilesRead(
    DataCollectorDoneCallback on_data_collected_callback,
    scoped_refptr<base::SequencedTaskRunner> task_runner_for_redaction_tool,
    scoped_refptr<redaction::RedactionToolContainer> redaction_tool_container,
    base::expected<CollectedFiles, SupportToolError> result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!result.has_value()) {
    std::move(on_data_collected_callback).Run(result.error());
    return;
  }
  task_runner_for_redaction_tool->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&DetectPIIInFiles, std::move(redaction_tool_container),
                     std::move(*result)),
      base::BindOnce(&UpdaterDataCollector::OnPIIDetected,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(on_data_collected_callback)));
}

void UpdaterDataCollector::OnPIIDetected(
    DataCollectorDoneCallback callback,
    std::pair<CollectedFiles, PIIMap> result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  collected_files_ = std::move(result.first);
  pii_map_ = std::move(result.second);
  std::move(callback).Run(std::nullopt);
}

// Export pipeline: redaction runner (redact PII) -> ThreadPool (write files) ->
// caller sequence (notify).
void UpdaterDataCollector::ExportCollectedDataWithPII(
    redaction::PIITypeSet pii_types_to_keep,
    base::FilePath target_directory,
    scoped_refptr<base::SequencedTaskRunner> task_runner_for_redaction_tool,
    scoped_refptr<redaction::RedactionToolContainer> redaction_tool_container,
    DataCollectorDoneCallback on_exported_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (!collected_files_.has_value()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &UpdaterDataCollector::RunDoneCallback,
            weak_ptr_factory_.GetWeakPtr(), std::move(on_exported_callback),
            SupportToolError(SupportToolErrorCode::kDataCollectorError,
                             "No collected updater data to export")));
    return;
  }

  CollectedFiles files = std::move(*collected_files_);
  collected_files_.reset();

  task_runner_for_redaction_tool->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&RedactFiles, std::move(redaction_tool_container),
                     std::move(pii_types_to_keep), std::move(files)),
      base::BindOnce(
          &UpdaterDataCollector::OnPIIRedacted, weak_ptr_factory_.GetWeakPtr(),
          std::move(target_directory), std::move(on_exported_callback)));
}

void UpdaterDataCollector::OnPIIRedacted(
    base::FilePath target_directory,
    DataCollectorDoneCallback on_exported_callback,
    CollectedFiles redacted_files) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(&WriteOutputFiles, std::move(target_directory),
                     std::move(redacted_files)),
      base::BindOnce(&UpdaterDataCollector::RunDoneCallback,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(on_exported_callback)));
}

void UpdaterDataCollector::RunDoneCallback(
    DataCollectorDoneCallback callback,
    std::optional<SupportToolError> error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::move(callback).Run(std::move(error));
}
