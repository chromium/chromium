// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/support_tool/support_tool_handler.h"

#include <algorithm>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/barrier_closure.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/check_op.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_util.h"
#include "base/task/bind_post_task.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/browser/support_tool/data_collector.h"
#include "chrome/browser/support_tool/data_collector_utils.h"
#include "chrome/browser/support_tool/support_packet_metadata.h"
#include "components/feedback/redaction_tool/pii_types.h"
#include "components/feedback/redaction_tool/redaction_tool.h"
#include "third_party/zlib/google/zip.h"

namespace {

// Filter callback for `zip::Zip` that rejects symbolic links and junctions
// inside the staging directory. Sets `*saw_symlink` so `ZipOutput` fails closed
// and deletes the archive if any link is encountered.
bool RejectSymlinkEntry(bool* saw_symlink, const base::FilePath& path) {
  if (base::IsLink(path)) {
    LOG(ERROR) << "Refusing to archive symlink in support tool staging dir";
    *saw_symlink = true;
    return false;
  }
  return true;
}

// Zip archives the contents of `src_path` into `target_path`. Adds ".zip"
// extension to target file path. Deletes `src_path` synchronously before
// returning. Returns the path of zip archive on success, an empty path
// otherwise.
base::FilePath ZipOutput(base::FilePath src_path, base::FilePath target_path) {
  base::ScopedClosureRunner cleanup_src_dir(
      base::GetDeletePathRecursivelyCallback(src_path));
  if (base::IsLink(src_path.StripTrailingSeparators())) {
    LOG(ERROR) << "Refusing to archive symlink staging directory";
    return base::FilePath();
  }
  base::FilePath zip_path = target_path.AddExtension(FILE_PATH_LITERAL(".zip"));
  if (base::IsLink(zip_path)) {
    LOG(ERROR) << "Refusing to overwrite symlink zip destination";
    return base::FilePath();
  }

  bool saw_symlink = false;
  zip::ZipParams params{
      .src_dir = src_path,
      // Safe because `zip::Zip()` invokes `filter_callback` synchronously.
      .filter_callback = base::BindRepeating(&RejectSymlinkEntry,
                                             base::Unretained(&saw_symlink)),
      .include_hidden_files = true,
  };
#if BUILDFLAG(IS_POSIX)
  base::File dest_file(zip_path, base::File::FLAG_CREATE_ALWAYS |
                                     base::File::FLAG_WRITE |
                                     base::File::FLAG_NO_FOLLOW);
  if (!dest_file.IsValid()) {
    LOG(ERROR) << "Couldn't open zip file for writing";
    return base::FilePath();
  }
  params.dest_fd = dest_file.GetPlatformFile();
#else
  // Verify an existing destination is writable before calling `zip::Zip()` so
  // the error path does not delete a pre-existing read-only file or directory.
  if (base::PathExists(zip_path) &&
      !base::File(zip_path, base::File::FLAG_OPEN | base::File::FLAG_WRITE)
           .IsValid()) {
    LOG(ERROR) << "Couldn't open zip file for writing";
    return base::FilePath();
  }
  params.dest_file = zip_path;
#endif

  if (!zip::Zip(params) || saw_symlink) {
    LOG(ERROR) << "Couldn't zip files";
#if BUILDFLAG(IS_POSIX)
    dest_file.Close();
#endif
    base::DeleteFile(zip_path);
    return base::FilePath();
  }
  return zip_path;
}

// Creates a unique temp directory under `target_path.DirName()` to store the
// output files so staging does not live in the shared system temp directory
// (which on macOS is accessible to sandboxed helper processes via
// `darwin-user-temp-dir`). The caller is responsible for deleting the returned
// directory. Returns an empty FilePath in case of an error.
base::FilePath CreateTempDirForOutput(const base::FilePath& target_path) {
  if (target_path.empty()) {
    LOG(ERROR) << "Target path is empty.";
    return base::FilePath{};
  }
  base::FilePath parent_dir = target_path.DirName();
#if BUILDFLAG(IS_POSIX)
  std::optional<base::FilePath> absolute_parent =
      base::MakeAbsoluteFilePathNoResolveSymbolicLinks(parent_dir);
  if (!absolute_parent) {
    LOG(ERROR) << "Unable to normalize target directory.";
    return base::FilePath{};
  }
  parent_dir = std::move(*absolute_parent);
#else
  parent_dir = base::MakeAbsoluteFilePath(parent_dir);
  if (parent_dir.empty()) {
    LOG(ERROR) << "Unable to normalize target directory.";
    return base::FilePath{};
  }
#endif
  if (!base::DirectoryExists(parent_dir)) {
    LOG(ERROR) << "Target directory does not exist.";
    return base::FilePath{};
  }
  base::FilePath temp_dir;
  if (!base::CreateTemporaryDirInDir(
          parent_dir, FILE_PATH_LITERAL(".support_tool_"), &temp_dir)) {
    LOG(ERROR) << "Unable to create temp dir.";
    return base::FilePath{};
  }
  return temp_dir;
}

void DeleteTempDirAsync(base::FilePath temp_dir) {
  if (temp_dir.empty()) {
    return;
  }
  base::ThreadPool::PostTask(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
       base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
      base::GetDeletePathRecursivelyCallback(std::move(temp_dir)));
}

}  // namespace

SupportToolHandler::SupportToolHandler()
    : SupportToolHandler(/*case_id=*/std::string(),
                         /*email_address=*/std::string(),
                         /*issue_description=*/std::string(),
                         std::nullopt) {}

SupportToolHandler::SupportToolHandler(std::string case_id,
                                       std::string email_address,
                                       std::string issue_description,
                                       std::optional<std::string> upload_id)
    : metadata_(case_id, email_address, issue_description, upload_id),
      task_runner_for_redaction_tool_(
          base::ThreadPool::CreateSequencedTaskRunner(
              {base::TaskPriority::USER_VISIBLE,
               base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN})),
      redaction_tool_container_(
          base::MakeRefCounted<redaction::RedactionToolContainer>(
              task_runner_for_redaction_tool_)) {}

SupportToolHandler::~SupportToolHandler() {
  CleanUp();
}

void SupportToolHandler::CleanUp() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Clean the temporary directory in a worker thread if it hasn't been removed
  // yet.
  DeleteTempDirAsync(std::exchange(temp_dir_, base::FilePath()));
}

const std::string& SupportToolHandler::GetCaseId() {
  return metadata_.GetCaseId();
}

const base::Time& SupportToolHandler::GetDataCollectionTimestamp() {
  return data_collection_timestamp_;
}

void SupportToolHandler::AddDataCollector(
    std::unique_ptr<DataCollector> collector) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(collector, base::NotFatalUntil::M163);
  data_collectors_.emplace_back(std::move(collector));
}

const std::vector<std::unique_ptr<DataCollector>>&
SupportToolHandler::GetDataCollectorsForTesting() {
  CHECK_IS_TEST();
  return data_collectors_;
}

void SupportToolHandler::CollectSupportData(
    SupportToolDataCollectedCallback on_data_collection_done_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!on_data_collection_done_callback.is_null(), base::NotFatalUntil::M163);
  // TODO(crbug.com/591569829): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(!data_collectors_.empty());

  on_data_collection_done_callback_ =
      std::move(on_data_collection_done_callback);

  base::RepeatingClosure collect_data_barrier_closure = base::BarrierClosure(
      data_collectors_.size(),
      base::BindOnce(&SupportToolHandler::OnAllDataCollected,
                     weak_ptr_factory_.GetWeakPtr()));

  data_collection_timestamp_ = base::Time::NowFromSystemTime();

  for (auto& data_collector : data_collectors_) {
    // DataCollectors will use `redaction_tool_container_` on
    // `task_runner_for_redaction_tool_` to redact PII from the collected logs.
    // All DataCollectors will use the same RedactionTool instance on the same
    // task runner as we need to replace the same PII data with the same
    // place-holder strings (that are stored in RedactionTool instance's data
    // member) in all collected logs to avoid confusing the reader.
    data_collector->CollectDataAndDetectPII(
        base::BindOnce(&SupportToolHandler::OnDataCollected,
                       weak_ptr_factory_.GetWeakPtr(),
                       collect_data_barrier_closure),
        task_runner_for_redaction_tool_, redaction_tool_container_);
  }
}

void SupportToolHandler::OnDataCollected(
    base::RepeatingClosure barrier_closure,
    std::optional<SupportToolError> error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (error) {
    collected_errors_.insert(error.value());
  }
  std::move(barrier_closure).Run();
}

void SupportToolHandler::AddDetectedPII(const PIIMap& pii_map) {
  MergePIIMaps(detected_pii_, pii_map);
}

void SupportToolHandler::OnAllDataCollected() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (auto& data_collector : data_collectors_) {
    AddDetectedPII(data_collector->GetDetectedPII());
  }

  metadata_.InsertErrors(collected_errors_);

  metadata_.PopulateMetadataContents(
      data_collection_timestamp_, data_collectors_,
      base::BindOnce(&SupportToolHandler::OnMetadataContentsPopulated,
                     weak_ptr_factory_.GetWeakPtr()));
}

void SupportToolHandler::OnMetadataContentsPopulated() {
  AddDetectedPII(metadata_.GetPII());
  std::move(on_data_collection_done_callback_)
      .Run(detected_pii_, collected_errors_);
}

void SupportToolHandler::ExportCollectedData(
    redaction::PIITypeSet pii_types_to_keep,
    base::FilePath target_path,
    SupportToolDataExportedCallback on_data_exported_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Clear the set of previously collected errors.
  collected_errors_.clear();

  on_data_export_done_callback_ = std::move(on_data_exported_callback);

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
      base::BindOnce(&CreateTempDirForOutput, target_path),
      base::BindOnce(
          [](base::WeakPtr<SupportToolHandler> handler,
             redaction::PIITypeSet pii_types_to_keep,
             base::FilePath target_path, base::FilePath tmp_path) {
            if (handler) {
              handler->ExportIntoTempDir(std::move(pii_types_to_keep),
                                         std::move(target_path),
                                         std::move(tmp_path));
            } else {
              DeleteTempDirAsync(std::move(tmp_path));
            }
          },
          weak_ptr_factory_.GetWeakPtr(), std::move(pii_types_to_keep),
          target_path));
}

void SupportToolHandler::ExportIntoTempDir(
    redaction::PIITypeSet pii_types_to_keep,
    base::FilePath target_path,
    base::FilePath tmp_path) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (tmp_path.empty()) {
    collected_errors_.insert(
        {SupportToolErrorCode::kDataExportError,
         "Failed to create temporary directory for output."});
    std::move(on_data_export_done_callback_)
        .Run(base::FilePath(), collected_errors_);
    return;
  }

  temp_dir_ = tmp_path;

  base::RepeatingClosure export_data_barrier_closure = base::BarrierClosure(
      data_collectors_.size(),
      base::BindOnce(&SupportToolHandler::OnAllDataCollectorsDoneExporting,
                     weak_ptr_factory_.GetWeakPtr(), temp_dir_, target_path,
                     pii_types_to_keep));

  for (auto& data_collector : data_collectors_) {
    data_collector->ExportCollectedDataWithPII(
        pii_types_to_keep, temp_dir_, task_runner_for_redaction_tool_,
        redaction_tool_container_,
        base::BindOnce(&SupportToolHandler::OnDataCollectorDoneExporting,
                       weak_ptr_factory_.GetWeakPtr(),
                       export_data_barrier_closure));
  }
}

void SupportToolHandler::OnDataCollectorDoneExporting(
    base::RepeatingClosure barrier_closure,
    std::optional<SupportToolError> error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (error) {
    collected_errors_.insert(error.value());
  }
  std::move(barrier_closure).Run();
}

void SupportToolHandler::OnAllDataCollectorsDoneExporting(
    base::FilePath tmp_path,
    base::FilePath target_path,
    redaction::PIITypeSet pii_types_to_keep) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  metadata_.InsertErrors(collected_errors_);
  metadata_.WriteMetadataFile(
      tmp_path, pii_types_to_keep,
      base::BindOnce(&SupportToolHandler::OnMetadataFileWritten,
                     weak_ptr_factory_.GetWeakPtr(), tmp_path, target_path));
}

void SupportToolHandler::OnMetadataFileWritten(base::FilePath tmp_path,
                                               base::FilePath target_path) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK_EQ(tmp_path, temp_dir_);
  // `ZipOutput` deletes `tmp_path` (which equals `temp_dir_`) synchronously
  // when archiving finishes. Clear `temp_dir_` here so `CleanUp()` /
  // `~SupportToolHandler()` does not race to delete the same directory while
  // `ZipOutput` is still running.
  temp_dir_.clear();
  // Archive the contents in the `tmp_path` into `target_path` in a zip file.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
      base::BindOnce(&ZipOutput, std::move(tmp_path), std::move(target_path)),
      base::BindOnce(&SupportToolHandler::OnDataExportDone,
                     weak_ptr_factory_.GetWeakPtr()));
}

void SupportToolHandler::OnDataExportDone(base::FilePath exported_path) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (exported_path.empty()) {
    collected_errors_.insert({SupportToolErrorCode::kDataExportError,
                              "Failed to archive the output files."});
  }
  std::move(on_data_export_done_callback_)
      .Run(exported_path, collected_errors_);
}
