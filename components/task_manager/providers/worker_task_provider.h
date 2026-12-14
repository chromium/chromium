// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TASK_MANAGER_PROVIDERS_WORKER_TASK_PROVIDER_H_
#define COMPONENTS_TASK_MANAGER_PROVIDERS_WORKER_TASK_PROVIDER_H_

#include <memory>

#include "base/containers/flat_map.h"
#include "base/memory/raw_ptr.h"
#include "components/task_manager/task_provider.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace task_manager {

class PerBrowserContextWorkerTaskTracker;

// Provides tasks for the dedicated, shared and service workers of a set of
// browser contexts. The embedder decides which browser contexts are observed:
// subclasses implement StartObservingBrowserContexts() and
// StopObservingBrowserContexts(), and report contexts through
// AddBrowserContext() and RemoveBrowserContext(). A browser context that was
// added must be removed before it is destroyed.
class WorkerTaskProvider : public TaskProvider {
 public:
  WorkerTaskProvider();
  ~WorkerTaskProvider() override;

  WorkerTaskProvider(const WorkerTaskProvider& other) = delete;
  WorkerTaskProvider& operator=(const WorkerTaskProvider& other) = delete;

  // task_manager::TaskProvider:
  Task* GetTaskOfUrlRequest(int child_id, int route_id) override;

  // Invoked by the PerBrowserContextWorkerTaskTrackers when a new task is
  // created or deleted.
  void OnWorkerTaskAdded(Task* worker_task);
  void OnWorkerTaskRemoved(Task* worker_task);

 protected:
  // Starts showing the workers of `browser_context`, which must not have been
  // added already.
  void AddBrowserContext(content::BrowserContext* browser_context);

  // Stops showing the workers of `browser_context`, which must have been added.
  // Subclasses must call this before `browser_context` is destroyed: until
  // then, this class keeps the pointer, and a tracker observes the worker
  // services of the context's StoragePartition.
  void RemoveBrowserContext(content::BrowserContext* browser_context);

  // Called when this provider starts/stops updating. Implementations should
  // add all relevant existing browser contexts in
  // StartObservingBrowserContexts() and keep the set up to date until
  // StopObservingBrowserContexts().
  virtual void StartObservingBrowserContexts() = 0;
  virtual void StopObservingBrowserContexts() = 0;

 private:
  // task_manager::TaskProvider:
  void StartUpdating() override;
  void StopUpdating() override;

  // Observes all types of workers for a given browser context.
  base::flat_map<raw_ptr<content::BrowserContext>,
                 std::unique_ptr<PerBrowserContextWorkerTaskTracker>>
      per_browser_context_worker_task_trackers_;
};

}  // namespace task_manager

#endif  // COMPONENTS_TASK_MANAGER_PROVIDERS_WORKER_TASK_PROVIDER_H_
