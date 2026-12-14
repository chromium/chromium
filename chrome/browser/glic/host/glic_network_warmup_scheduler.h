// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_NETWORK_WARMUP_SCHEDULER_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_NETWORK_WARMUP_SCHEDULER_H_

#include <memory>

#include "base/functional/callback.h"
#include "base/time/time.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/memory/weak_ptr.h"
#include "components/background_task_scheduler/background_task.h"

namespace background_task {
class BackgroundTaskScheduler;
}  // namespace background_task
#endif

class Profile;

namespace glic {

// Abstracts delayed scheduling of network warmup tasks.
//
// On desktop, schedules an in-process delayed task. On Android, schedules both
// an in-process delayed task and a persisted BackgroundTaskScheduler
// OneOffInfo job using first-in-wins semantics (whichever fires first cancels
// the other).
class GlicNetworkWarmupScheduler {
 public:
  // Creates a platform-appropriate scheduler. `on_run` is invoked when a
  // scheduled task fires and must call its `on_finished` closure (if non-null)
  // once any triggered work completes (synchronously if nothing async was
  // started). `on_cancel` is invoked if the platform preempts an in-flight
  // background task.
  static std::unique_ptr<GlicNetworkWarmupScheduler> Create(
      bool allow_cellular,
      base::RepeatingCallback<void(base::OnceClosure on_finished)> on_run,
      base::RepeatingClosure on_cancel);

#if BUILDFLAG(IS_ANDROID)
  static void SetBackgroundTaskSchedulerForTesting(
      background_task::BackgroundTaskScheduler* scheduler);
#endif

  virtual ~GlicNetworkWarmupScheduler() = default;

  // Schedules the task to run after `delay`, replacing any previously scheduled
  // task. If `persist_across_restarts` is false, schedules only in-process and
  // cancels any previously persisted background task scheduled by this
  // instance.
  virtual void Schedule(base::TimeDelta delay,
                        bool persist_across_restarts) = 0;

  // Cancels any pending scheduled task (both in-process and persisted).
  virtual void Cancel() = 0;

#if BUILDFLAG(IS_ANDROID)
  // Called by GlicNetworkWarmupBackgroundTask when Android wakes Chrome for
  // the scheduled OneOffInfo job.
  virtual void OnBackgroundTaskStarted(
      background_task::TaskFinishedCallback callback);

  // Called by GlicNetworkWarmupBackgroundTask when Android preempts the job.
  // Returns true if the OS should reschedule the interrupted job.
  virtual bool OnBackgroundTaskStopped();

  // Returns a weak pointer to this scheduler (or null if unsupported).
  virtual base::WeakPtr<GlicNetworkWarmupScheduler> GetWeakPtr();
#endif
};

#if BUILDFLAG(IS_ANDROID)
// Android BackgroundTask that wakes Chrome via a persisted OneOffInfo job to
// refresh the Glic HTTP disk cache via GlicKeyedService's
// GlicNetworkWarmupController without creating a renderer process.
class GlicNetworkWarmupBackgroundTask : public background_task::BackgroundTask {
 public:
  using SchedulerLookupCallback =
      base::RepeatingCallback<GlicNetworkWarmupScheduler*(Profile*)>;

  GlicNetworkWarmupBackgroundTask();
  explicit GlicNetworkWarmupBackgroundTask(
      SchedulerLookupCallback scheduler_lookup_for_testing);
  ~GlicNetworkWarmupBackgroundTask() override;

  GlicNetworkWarmupBackgroundTask(const GlicNetworkWarmupBackgroundTask&) =
      delete;
  GlicNetworkWarmupBackgroundTask& operator=(
      const GlicNetworkWarmupBackgroundTask&) = delete;

  // background_task::BackgroundTask:
  void OnStartTaskInReducedMode(
      const background_task::TaskParameters& task_params,
      background_task::TaskFinishedCallback callback,
      SimpleFactoryKey* key) override;
  void OnStartTaskWithFullBrowser(
      const background_task::TaskParameters& task_params,
      background_task::TaskFinishedCallback callback,
      content::BrowserContext* browser_context) override;
  void OnFullBrowserLoaded(content::BrowserContext* browser_context) override;
  bool OnStopTask(const background_task::TaskParameters& task_params) override;

 private:
  void Run(background_task::TaskFinishedCallback callback,
           content::BrowserContext* browser_context);

  SchedulerLookupCallback scheduler_lookup_;
  background_task::TaskFinishedCallback callback_;
  base::WeakPtr<GlicNetworkWarmupScheduler> scheduler_;
};
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_NETWORK_WARMUP_SCHEDULER_H_
