// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/task_manager/providers/render_process_host_task_provider.h"

#include <utility>

#include "base/process/process.h"
#include "components/task_manager/providers/child_process_task.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_process_host.h"

using content::BrowserThread;
using content::RenderProcessHost;

namespace task_manager {

RenderProcessHostTaskProvider::RenderProcessHostTaskProvider(
    EmbedderTitleCallback embedder_title_callback)
    : embedder_title_callback_(std::move(embedder_title_callback)) {}

RenderProcessHostTaskProvider::~RenderProcessHostTaskProvider() = default;

Task* RenderProcessHostTaskProvider::GetTaskOfUrlRequest(int child_id,
                                                         int route_id) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);
  auto itr = tasks_by_rph_id_.find(content::ChildProcessId(child_id));
  return itr != tasks_by_rph_id_.end() ? itr->second.get() : nullptr;
}

void RenderProcessHostTaskProvider::StartUpdating() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);
  CHECK(tasks_by_rph_id_.empty(), base::NotFatalUntil::M162);
  for (RenderProcessHost::iterator it(RenderProcessHost::AllHostsIterator());
       !it.IsAtEnd(); it.Advance()) {
    RenderProcessHost* host = it.GetCurrentValue();
    host_observation_.AddObservation(host);
    if (host->GetProcess().IsValid()) {
      CreateTask(host);
    } else {
      // If the host isn't ready, do nothing and wait for the
      // OnRenderProcessHostCreated() notification.
    }
  }

  is_updating_ = true;
}

void RenderProcessHostTaskProvider::StopUpdating() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);

  // Then delete all tasks (if any).
  host_observation_.RemoveAllObservations();
  tasks_by_rph_id_.clear();

  is_updating_ = false;
}

void RenderProcessHostTaskProvider::CreateTask(
    content::RenderProcessHost* host) {
  // Checks that the task by RenderProcessHost ID isn't already a task in the
  // map and deletes it if it is so they new task can be cleanly added.
  const content::ChildProcessId render_process_host_id = host->GetID();
  DeleteTask(render_process_host_id);

  // TODO(cburn): plumb out something from RPH so the title can be set here.
  // Create the task and notify the observer.
  auto subtype = ChildProcessTask::ProcessSubtype::kUnknownRenderProcess;
  std::u16string title;
  if (embedder_title_callback_) {
    if (std::optional<std::u16string> embedder_title =
            embedder_title_callback_.Run(*host)) {
      subtype = ChildProcessTask::ProcessSubtype::kEmbedderRenderProcess;
      title = std::move(*embedder_title);
    }
  }
  std::unique_ptr<ChildProcessTask>& task =
      tasks_by_rph_id_[render_process_host_id];
  task = std::make_unique<ChildProcessTask>(*host, subtype, title);
  NotifyObserverTaskAdded(task.get());
}

void RenderProcessHostTaskProvider::DeleteTask(
    const content::ChildProcessId render_process_host_id) {
  auto itr = tasks_by_rph_id_.find(render_process_host_id);
  // If the render process host id isn't being tracked in `tasks_by_rph_id` do
  // nothing.
  if (itr == tasks_by_rph_id_.end()) {
    return;
  }

  NotifyObserverTaskRemoved(itr->second.get());

  // Finally delete the task.
  tasks_by_rph_id_.erase(itr);
}

void RenderProcessHostTaskProvider::OnRenderProcessLaunched(
    content::RenderProcessHost* host) {
  if (is_updating_) {
    CreateTask(host);
    // If the host is reused after the process exited, it is possible to get a
    // second created notification for the same host.
    if (!host_observation_.IsObservingSource(host)) {
      host_observation_.AddObservation(host);
    }
  }
}

void RenderProcessHostTaskProvider::RenderProcessExited(
    content::RenderProcessHost* host,
    const content::ChildProcessTerminationInfo& info) {
  DeleteTask(host->GetID());
  host_observation_.RemoveObservation(host);
}

void RenderProcessHostTaskProvider::RenderProcessHostDestroyed(
    content::RenderProcessHost* host) {
  DeleteTask(host->GetID());
  host_observation_.RemoveObservation(host);
}

}  // namespace task_manager
