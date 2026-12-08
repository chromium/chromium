// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_SYSTEM_LOGS_SINGLE_LOG_FILE_LOG_SOURCE_H_
#define CHROME_BROWSER_ASH_SYSTEM_LOGS_SINGLE_LOG_FILE_LOG_SOURCE_H_

#include <stddef.h>

#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/threading/sequence_bound.h"
#include "components/feedback/system_logs/system_logs_source.h"

namespace system_logs {

// Gathers log data from a single source, possibly incrementally.
class SingleLogFileLogSource : public SystemLogsSource {
 public:
  enum class SupportedSource {
    // For /var/log/messages.
    kMessages,

    // For /var/log/ui/ui.LATEST.
    kUiLatest,

    // For /var/log/atrus.log.
    kAtrusLog,

    // For /var/log/net.log.
    kNetLog,

    // For /var/log/eventlog.txt.
    kEventLog,

    // For /var/log/update_engine.log.
    kUpdateEngineLog,

    // For /var/log/power_manager/powerd.LATEST.
    kPowerdLatest,

    // For /var/log/power_manager/powerd.PREVIOUS.
    kPowerdPrevious,
  };

  explicit SingleLogFileLogSource(SupportedSource source);

  SingleLogFileLogSource(const SingleLogFileLogSource&) = delete;
  SingleLogFileLogSource& operator=(const SingleLogFileLogSource&) = delete;

  ~SingleLogFileLogSource() override;

  // system_logs::SystemLogsSource:
  void Fetch(SysLogsSourceCallback callback) override;

  void SetMaxReadSizeForTesting(size_t max_read_size);

 private:
  friend class SingleLogFileLogSourceTest;

  // State and file I/O logic owned and accessed exclusively on |task_runner_|
  // via |file_state_|.
  class FileState;

  void SetLogFileDirPathForTesting(const base::FilePath& log_file_dir_path);

  // The source type.
  const SupportedSource source_type_;

  // Runs the blocking file reads. Sequenced so that overlapping Fetch() calls
  // and test configuration helpers don't race on |file_state_|.
  const scoped_refptr<base::SequencedTaskRunner> task_runner_;

  // Owns the per-file state on |task_runner_| so that an in-flight read
  // completes before destruction even if this SingleLogFileLogSource is
  // destroyed first, and the file handle is always closed on |task_runner_|.
  base::SequenceBound<FileState> file_state_;
};

}  // namespace system_logs

#endif  // CHROME_BROWSER_ASH_SYSTEM_LOGS_SINGLE_LOG_FILE_LOG_SOURCE_H_
