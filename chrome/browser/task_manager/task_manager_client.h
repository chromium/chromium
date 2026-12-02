// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TASK_MANAGER_TASK_MANAGER_CLIENT_H_
#define CHROME_BROWSER_TASK_MANAGER_TASK_MANAGER_CLIENT_H_

#include <memory>
#include <vector>

#include "base/files/file_path.h"
#include "build/build_config.h"

namespace task_manager {

class TaskProvider;

// Lets the embedder supply the embedder-specific pieces of the task manager.
//
// Lifetime and threading:
// - There is at most one client per process. Creating it makes it the global
//   client, and destroying it unsets it.
// - The embedder creates the client at startup, before the task manager is
//   first created (TaskManagerImpl reads its providers only once), and
//   destroys it at shutdown, after the last task manager use.
// - All methods are called on the UI thread.
//
// Tests that need a client create one, typically a NullTaskManagerClient
// (chrome/browser/task_manager:test_support).
class TaskManagerClient {
 public:
  // Returns the global client. It must exist.
  static TaskManagerClient& Get();

  TaskManagerClient(const TaskManagerClient&) = delete;
  TaskManagerClient& operator=(const TaskManagerClient&) = delete;
  virtual ~TaskManagerClient();

  // Returns the task providers the task manager should observe. Called once,
  // when the task manager is created.
  virtual std::vector<std::unique_ptr<TaskProvider>> CreateTaskProviders() = 0;

#if BUILDFLAG(IS_WIN)
  // Returns the executable name of the browser process, in addition to the
  // current executable, that the shared sampler should treat as the browser.
  virtual base::FilePath GetBrowserProcessExecutableName() const = 0;
#endif

 protected:
  TaskManagerClient();
};

}  // namespace task_manager

#endif  // CHROME_BROWSER_TASK_MANAGER_TASK_MANAGER_CLIENT_H_
