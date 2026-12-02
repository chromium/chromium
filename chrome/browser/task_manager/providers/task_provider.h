// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TASK_MANAGER_PROVIDERS_TASK_PROVIDER_H_
#define CHROME_BROWSER_TASK_MANAGER_PROVIDERS_TASK_PROVIDER_H_

#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/task_manager/providers/task_provider_observer.h"

namespace task_manager {

#if BUILDFLAG(IS_CHROMEOS)
class VmMemorySampler;
#endif  // BUILDFLAG(IS_CHROMEOS)

// Defines the interface for task providers. A concrete task provider must be
// able to collect all the tasks of a particular type which this provider
// supports as well as track any tasks addition / removal. Once StartUpdating()
// is called, the provider is responsible for notifying the observer about the
// tasks it's tracking. The TaskProviders own the tasks they provide.
class TaskProvider {
 public:
  TaskProvider();
  TaskProvider(const TaskProvider&) = delete;
  TaskProvider& operator=(const TaskProvider&) = delete;
  virtual ~TaskProvider();

  // Should return the task associated to the specified IDs from a
  // |content::ResourceRequestInfo| that represents a |URLRequest|. A value of
  // nullptr will be returned if the desired task does not belong to this
  // provider.
  //
  // |child_id| is the unique ID of the host of the child process requestor.
  // |route_id| is the ID of the IPC route for the URLRequest (this identifies
  // the RenderFrame in the renderer that initiated the request). |route_id|
  // may be ignored if |child_id| is not a renderer process.
  virtual Task* GetTaskOfUrlRequest(int child_id, int route_id) = 0;

#if BUILDFLAG(IS_CHROMEOS)
  // Returns the sampler for the memory of processes that run inside a VM, or
  // nullptr. The task manager asks once, when it is created, and keeps the
  // pointer: it must be the same and stay valid for the whole lifetime of
  // this provider.
  //
  // The task manager supports only what ARC needs today:
  // - At most one of its providers may return a sampler.
  // - The sampler is used for the task groups of Task::ARC tasks, whichever
  //   provider added them.
  // - Only the providers that the client returns directly are asked, not the
  //   ones wrapped inside another provider (e.g. FallbackTaskProvider).
  virtual VmMemorySampler* GetVmMemorySampler();
#endif  // BUILDFLAG(IS_CHROMEOS)

  // Set the sole observer of this provider. It's an error to set an observer
  // if there's already one there.
  void SetObserver(TaskProviderObserver* observer);

  // Clears the currently set observer for this provider. It's an error to clear
  // the observer if there's no one set.
  void ClearObserver();

 protected:
  // Indicates if this instance is currently tracking tasks. Will return true
  // between the calls to StartUpdating() and StopUpdating().
  bool IsUpdating() const;

  // Used by concrete task providers to notify the observer of tasks addition/
  // removal/renderer unresponsive. These methods should only be called after
  // StartUpdating() has been called and before StopUpdating() is called.
  void NotifyObserverTaskAdded(Task* task) const;
  void NotifyObserverTaskRemoved(Task* task) const;
  void NotifyObserverTaskUnresponsive(Task* task) const;
  void UpdateTaskProcessInfoAndNotifyObserver(
      Task* existing_task,
      base::ProcessHandle new_process_handle,
      base::ProcessId new_process_id) const;
#if BUILDFLAG(IS_CHROMEOS)
  void NotifyObserverTaskIdsListToBeInvalidated() const;
#endif

 private:
  // This will be called once an observer is set for this provider. When it is
  // called, the concrete provider must notify the observer of all pre-existing
  // tasks as well as track new addition and terminations and notify the
  // observer of these changes.
  virtual void StartUpdating() = 0;

  // This will be called once the observer is cleared, at which point the
  // provider can stop tracking tasks addition / removal and can clear its own
  // resources.
  virtual void StopUpdating() = 0;

  // We support only one single obsever which will be the sampler in this case.
  raw_ptr<TaskProviderObserver> observer_;
};

}  // namespace task_manager

#endif  // CHROME_BROWSER_TASK_MANAGER_PROVIDERS_TASK_PROVIDER_H_
