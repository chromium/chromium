// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SUPPORT_TOOL_UPDATER_DATA_COLLECTOR_H_
#define CHROME_BROWSER_SUPPORT_TOOL_UPDATER_DATA_COLLECTOR_H_

#include <map>
#include <optional>
#include <string>
#include <utility>

#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/expected.h"
#include "chrome/browser/support_tool/data_collector.h"
#include "chrome/updater/updater_scope.h"
#include "chrome/updater/util/util.h"
#include "components/feedback/redaction_tool/pii_types.h"
#include "components/feedback/redaction_tool/redaction_tool.h"

// UpdaterDataCollector gathers logs, history, and preferences from the Chrome
// Updater for both system and user scopes.
class UpdaterDataCollector final : public DataCollector {
 public:
  using CollectedFiles = std::map<base::FilePath, std::string>;

  // Initializes a collector which operates on the provided per-user and
  // per-system installation directories. These are primarily configurable to
  // facilitate testing. Directories need not exist on the filesystem, however
  // if either value is nullopt, CollectDataAndDetectPII fails with a
  // SupportCodeError.
  explicit UpdaterDataCollector(
      std::optional<base::FilePath> user_install_dir =
          updater::GetInstallDirectory(updater::UpdaterScope::kUser),
      std::optional<base::FilePath> system_install_dir =
          updater::GetInstallDirectory(updater::UpdaterScope::kSystem));
  ~UpdaterDataCollector() override;

  std::string GetName() const override;

  std::string GetDescription() const override;

  const PIIMap& GetDetectedPII() override;

  // Reads data from the updater's install directories into memory and detects
  // PII in the contents.
  void CollectDataAndDetectPII(
      DataCollectorDoneCallback on_data_collected_callback,
      scoped_refptr<base::SequencedTaskRunner> task_runner_for_redaction_tool,
      scoped_refptr<redaction::RedactionToolContainer> redaction_tool_container)
      override;

  // Redacts the in-memory copies made by CollectDataAndDetectPII and exports
  // them to `target_directory`. Fails with a SupportToolError if called before
  // CollectDataAndDetectPII succeeds or if data has already been exported.
  void ExportCollectedDataWithPII(
      redaction::PIITypeSet pii_types_to_keep,
      base::FilePath target_directory,
      scoped_refptr<base::SequencedTaskRunner> task_runner_for_redaction_tool,
      scoped_refptr<redaction::RedactionToolContainer> redaction_tool_container,
      DataCollectorDoneCallback on_exported_callback) override;

 private:
  void OnFilesRead(
      DataCollectorDoneCallback on_data_collected_callback,
      scoped_refptr<base::SequencedTaskRunner> task_runner_for_redaction_tool,
      scoped_refptr<redaction::RedactionToolContainer> redaction_tool_container,
      base::expected<CollectedFiles, SupportToolError> result);
  void OnPIIDetected(DataCollectorDoneCallback callback,
                     std::pair<CollectedFiles, PIIMap> result);
  void OnPIIRedacted(base::FilePath target_directory,
                     DataCollectorDoneCallback on_exported_callback,
                     CollectedFiles redacted_files);
  void RunDoneCallback(DataCollectorDoneCallback callback,
                       std::optional<SupportToolError> error);

  SEQUENCE_CHECKER(sequence_checker_);
  const std::optional<base::FilePath> user_install_dir_;
  const std::optional<base::FilePath> system_install_dir_;
  // Collected files keyed by path relative to the exported `updater` directory.
  std::optional<CollectedFiles> collected_files_;
  PIIMap pii_map_;
  base::WeakPtrFactory<UpdaterDataCollector> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_SUPPORT_TOOL_UPDATER_DATA_COLLECTOR_H_
