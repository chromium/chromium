// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/task_manager/providers/worker_task_provider.h"

#include "base/check.h"
#include "components/task_manager/providers/per_browser_context_worker_task_tracker.h"
#include "content/public/browser/browser_thread.h"

namespace task_manager {

WorkerTaskProvider::WorkerTaskProvider() = default;

WorkerTaskProvider::~WorkerTaskProvider() = default;

Task* WorkerTaskProvider::GetTaskOfUrlRequest(int child_id, int route_id) {
  return nullptr;
}

void WorkerTaskProvider::OnWorkerTaskAdded(Task* worker_task) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  NotifyObserverTaskAdded(worker_task);
}

void WorkerTaskProvider::OnWorkerTaskRemoved(Task* worker_task) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  // Do not forward the notification when StopUpdating() has been called, as the
  // observer is now null.
  if (!IsUpdating()) {
    return;
  }

  NotifyObserverTaskRemoved(worker_task);
}

void WorkerTaskProvider::AddBrowserContext(
    content::BrowserContext* browser_context) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  const bool inserted =
      per_browser_context_worker_task_trackers_
          .emplace(browser_context,
                   std::make_unique<PerBrowserContextWorkerTaskTracker>(
                       this, browser_context))
          .second;
  CHECK(inserted, base::NotFatalUntil::M162);
}

void WorkerTaskProvider::RemoveBrowserContext(
    content::BrowserContext* browser_context) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  auto it = per_browser_context_worker_task_trackers_.find(browser_context);
  CHECK(it != per_browser_context_worker_task_trackers_.end());
  per_browser_context_worker_task_trackers_.erase(it);
}

void WorkerTaskProvider::StartUpdating() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  StartObservingBrowserContexts();
}

void WorkerTaskProvider::StopUpdating() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  StopObservingBrowserContexts();

  // Clear all trackers to remove existing tasks.
  per_browser_context_worker_task_trackers_.clear();
}

}  // namespace task_manager
