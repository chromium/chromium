// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TASK_MANAGER_PROVIDERS_BROWSER_PROCESS_TASK_H_
#define COMPONENTS_TASK_MANAGER_PROVIDERS_BROWSER_PROCESS_TASK_H_

#include <stdint.h>

#include "base/byte_size.h"
#include "components/task_manager/task.h"
#include "content/public/common/child_process_id.h"

namespace task_manager {

// Defines the task that represents the one and only browser main process.
class BrowserProcessTask : public Task {
 public:
  explicit BrowserProcessTask(const gfx::ImageSkia& icon);
  BrowserProcessTask(const BrowserProcessTask&) = delete;
  BrowserProcessTask& operator=(const BrowserProcessTask&) = delete;
  ~BrowserProcessTask() override;

  // task_manager::Task:
  bool IsKillable() override;
  bool Kill() override;
  void Refresh(const base::TimeDelta& update_interval,
               int64_t refresh_flags) override;
  Type GetType() const override;
  content::ChildProcessId GetChildProcessUniqueID() const override;
  std::optional<base::ByteSize> GetSqliteMemoryUsed() const override;

 private:
  std::optional<base::ByteSize> used_sqlite_memory_;
};

}  // namespace task_manager

#endif  // COMPONENTS_TASK_MANAGER_PROVIDERS_BROWSER_PROCESS_TASK_H_
