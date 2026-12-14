// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TASK_MANAGER_PROVIDERS_RENDER_PROCESS_HOST_TASK_PROVIDER_H_
#define COMPONENTS_TASK_MANAGER_PROVIDERS_RENDER_PROCESS_HOST_TASK_PROVIDER_H_

#include <map>
#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_multi_source_observation.h"
#include "components/task_manager/task_provider.h"
#include "content/public/browser/render_process_host_creation_observer.h"
#include "content/public/browser/render_process_host_observer.h"
#include "content/public/common/child_process_id.h"

namespace task_manager {

class ChildProcessTask;

// This provides tasks that represent RenderProcessHost processes. It tracks the
// RPHs through the RenderProcessHostCreationObserver and
// RenderProcessHostObserver observer interfaces.
class RenderProcessHostTaskProvider
    : public TaskProvider,
      public content::RenderProcessHostCreationObserver,
      public content::RenderProcessHostObserver {
 public:
  // Returns a title if `host` is a render process the embedder uses for one of
  // its own features, so it is shown as such instead of as an unknown
  // renderer.
  using EmbedderTitleCallback =
      base::RepeatingCallback<std::optional<std::u16string>(
          content::RenderProcessHost& host)>;

  // `embedder_title_callback` may be null.
  explicit RenderProcessHostTaskProvider(
      EmbedderTitleCallback embedder_title_callback = EmbedderTitleCallback());
  RenderProcessHostTaskProvider(const RenderProcessHostTaskProvider&) = delete;
  RenderProcessHostTaskProvider& operator=(
      const RenderProcessHostTaskProvider&) = delete;
  ~RenderProcessHostTaskProvider() override;

  // task_manager::TaskProvider:
  Task* GetTaskOfUrlRequest(int child_id, int route_id) override;

  // content::RenderProcessHostCreationObserver:
  void OnRenderProcessLaunched(content::RenderProcessHost* host) override;

  // content::RenderProcessHostObserver:
  void RenderProcessExited(
      content::RenderProcessHost* host,
      const content::ChildProcessTerminationInfo& info) override;
  void RenderProcessHostDestroyed(content::RenderProcessHost* host) override;

 private:
  // task_manager::TaskProvider:
  void StartUpdating() override;
  void StopUpdating() override;

  // Creates a RenderProcessHostTask from the given `host` and notifies the
  // observer of its addition.
  void CreateTask(content::RenderProcessHost* host);

  // Deletes a RenderProcessHostTask whose `render_process_host_id` is provided
  // after notifying the observer of its deletion.
  void DeleteTask(const content::ChildProcessId render_process_host_id);

  const EmbedderTitleCallback embedder_title_callback_;

  // True if the provider is between StartUpdating() and StopUpdating().
  bool is_updating_ = false;

  std::map<content::ChildProcessId, std::unique_ptr<ChildProcessTask>>
      tasks_by_rph_id_;

  base::ScopedMultiSourceObservation<content::RenderProcessHost,
                                     content::RenderProcessHostObserver>
      host_observation_{this};

  // Always keep this the last member of this class to make sure it's the
  // first thing to be destructed.
  base::WeakPtrFactory<RenderProcessHostTaskProvider> weak_ptr_factory_{this};
};

}  // namespace task_manager

#endif  // COMPONENTS_TASK_MANAGER_PROVIDERS_RENDER_PROCESS_HOST_TASK_PROVIDER_H_
