// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TASK_MANAGER_PROVIDERS_CHILD_PROCESS_TASK_H_
#define COMPONENTS_TASK_MANAGER_PROVIDERS_CHILD_PROCESS_TASK_H_

#include <stdint.h>

#include <memory>

#include "base/byte_size.h"
#include "components/task_manager/task.h"
#include "content/public/common/child_process_id.h"

namespace base {
class Process;
}  // namespace base

namespace content {
struct ChildProcessData;
class RenderProcessHost;
}  // namespace content

namespace task_manager {

class ProcessResourceUsage;

// Represents several types of the browser's child processes such as
// a plugin or a GPU process, ... etc.
class ChildProcessTask : public Task {
 public:
  // ChildProcessData has a ProcessType but that's not always granular enough to
  // correctly determine what string to show as the name of the task. This enum
  // is used to provide that information.
  //
  // Please consult Task Manager OWNERs when adding a new ProcessSubType.
  // There is a dependency between Task Manager categories and a processes
  // subtype.
  enum class ProcessSubtype {
    kNoSubtype,
    // The "spare" render process, a render process used so that there is always
    // a render process ready to go.
    kSpareRenderProcess,
    // A render process the embedder uses for one of its own features; its title
    // comes from RenderProcessHostTaskProvider::EmbedderTitleCallback.
    kEmbedderRenderProcess,
    // A render process that is unknown and for which no provider is available.
    // Should not be used; all processes should be shown in the Task Manager.
    // See https://crbug.com/40528867 .
    kUnknownRenderProcess,
  };

  // Creates a child process task given its |data| and |process| which are
  // received from observing |content::BrowserChildProcessObserver|.
  ChildProcessTask(const content::ChildProcessData& data,
                   const base::Process& process);

  // Creates a child process task for a render process (such as a spare,
  // embedder-specific, or unknown render process host). `title` is only used
  // for kEmbedderRenderProcess.
  ChildProcessTask(content::RenderProcessHost& host,
                   ProcessSubtype subtype,
                   const std::u16string& title = std::u16string());

  ChildProcessTask(const ChildProcessTask&) = delete;
  ChildProcessTask& operator=(const ChildProcessTask&) = delete;
  ~ChildProcessTask() override;

  // task_manager::Task:
  bool IsKillable() override;
  bool Kill() override;
  void Refresh(const base::TimeDelta& update_interval,
               int64_t refresh_flags) override;
  Type GetType() const override;
  SubType GetSubType() const override;
  content::ChildProcessId GetChildProcessUniqueID() const override;
  std::optional<base::ByteSize> GetV8MemoryAllocated() const override;
  std::optional<base::ByteSize> GetV8MemoryUsed() const override;

 private:
  static gfx::ImageSkia* s_icon_;

  // The Mojo service wrapper that will provide us with the V8 memory usage of
  // the browser child process represented by this object.
  std::unique_ptr<ProcessResourceUsage> process_resources_sampler_;

  // The allocated and used V8 memory.
  std::optional<base::ByteSize> v8_memory_allocated_;
  std::optional<base::ByteSize> v8_memory_used_;

  // The unique ID of the child process. It is not the PID of the process.
  const content::ChildProcessId unique_child_process_id_;

  // The type of the child process. See |content::ProcessType|.
  const int process_type_;

  // The subtype of the child process.
  const ProcessSubtype process_subtype_;

  // Depending on the |process_type_|, determines whether this task uses V8
  // memory or not.
  const bool uses_v8_memory_;
};

}  // namespace task_manager

#endif  // COMPONENTS_TASK_MANAGER_PROVIDERS_CHILD_PROCESS_TASK_H_
