// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_network_warmup_scheduler.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/timer/timer.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/host/glic_network_warmer.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/profiles/profile.h"
#include "components/background_task_scheduler/background_task_scheduler.h"
#include "components/background_task_scheduler/background_task_scheduler_factory.h"
#include "components/background_task_scheduler/task_ids.h"
#include "components/background_task_scheduler/task_info.h"
#endif

namespace glic {

namespace {

#if BUILDFLAG(IS_ANDROID)
// Window added after `delay` for the OneOffInfo override deadline so
// JobScheduler can wait for unmetered Wi-Fi without immediately overriding the
// network constraint (matching Feed's RefreshTaskSchedulerImpl).
constexpr base::TimeDelta kAndroidBackgroundTaskWindow = base::Hours(24);

background_task::BackgroundTaskScheduler*
    g_background_task_scheduler_for_testing = nullptr;

GlicNetworkWarmupScheduler* DefaultLookupScheduler(Profile* profile) {
  GlicKeyedService* service = GlicKeyedService::Get(profile);
  GlicNetworkWarmupController* controller =
      service ? service->network_warmup_controller() : nullptr;
  return controller ? controller->scheduler() : nullptr;
}

class AndroidWarmupScheduler : public GlicNetworkWarmupScheduler {
 public:
  AndroidWarmupScheduler(
      bool allow_cellular,
      base::RepeatingCallback<void(base::OnceClosure)> on_run,
      base::RepeatingClosure on_cancel)
      : allow_cellular_(allow_cellular),
        on_run_(std::move(on_run)),
        on_cancel_(std::move(on_cancel)) {}

  ~AndroidWarmupScheduler() override {
    timer_.Stop();
    pending_bts_delay_.reset();
    if (active_bts_callback_) {
      std::move(active_bts_callback_).Run(/*needs_reschedule=*/false);
    }
  }

  void Schedule(base::TimeDelta delay, bool persist_across_restarts) override {
    timer_.Start(FROM_HERE, delay,
                 base::BindOnce(&AndroidWarmupScheduler::OnTimerFired,
                                base::Unretained(this)));

    if (!persist_across_restarts) {
      pending_bts_delay_.reset();
      if (!active_bts_callback_) {
        CancelBackgroundTask();
      }
      return;
    }

    if (active_bts_callback_) {
      // Defer scheduling the next OneOffInfo job until `active_bts_callback_`
      // completes; calling JobScheduler.schedule() with the same job ID while
      // the current job is active replaces it and triggers OnStopTask().
      pending_bts_delay_ = delay;
      return;
    }

    pending_bts_delay_.reset();
    ScheduleBackgroundTask(delay);
  }

  void Cancel() override {
    timer_.Stop();
    pending_bts_delay_.reset();
    if (!active_bts_callback_) {
      CancelBackgroundTask();
    }
  }

  void OnBackgroundTaskStarted(
      background_task::TaskFinishedCallback callback) override {
    timer_.Stop();
    bts_task_scheduled_ = false;
    pending_bts_delay_.reset();
    if (active_bts_callback_) {
      std::move(active_bts_callback_).Run(/*needs_reschedule=*/false);
    }
    active_bts_callback_ = std::move(callback);
    on_run_.Run(
        base::BindOnce(&AndroidWarmupScheduler::OnBackgroundTaskWorkFinished,
                       weak_ptr_factory_.GetWeakPtr()));
  }

  bool OnBackgroundTaskStopped() override {
    const bool was_active = !active_bts_callback_.is_null();
    active_bts_callback_.Reset();
    pending_bts_delay_.reset();
    if (was_active) {
      // Returning true asks Android JobScheduler to reschedule the job.
      bts_task_scheduled_ = true;
      on_cancel_.Run();
    }
    return was_active;
  }

  base::WeakPtr<GlicNetworkWarmupScheduler> GetWeakPtr() override {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  background_task::BackgroundTaskScheduler* GetBackgroundTaskScheduler() const {
    return g_background_task_scheduler_for_testing
               ? g_background_task_scheduler_for_testing
               : background_task::BackgroundTaskSchedulerFactory::
                     GetScheduler();
  }

  void OnTimerFired() {
    pending_bts_delay_.reset();
    if (!active_bts_callback_) {
      CancelBackgroundTask();
    }
    on_run_.Run(base::OnceClosure());
  }

  void OnBackgroundTaskWorkFinished() {
    if (!active_bts_callback_) {
      return;
    }
    auto callback = std::move(active_bts_callback_);
    std::optional<base::TimeDelta> next_delay =
        std::exchange(pending_bts_delay_, std::nullopt);
    base::WeakPtr<AndroidWarmupScheduler> weak_this =
        weak_ptr_factory_.GetWeakPtr();
    // Finish the current JobService invocation before scheduling the next
    // OneOffInfo with the same task ID (`BackgroundTaskJobService.taskFinished`
    // synchronously removes the task and calls `JobService.jobFinished` on the
    // UI thread before returning).
    std::move(callback).Run(/*needs_reschedule=*/false);
    if (weak_this && next_delay.has_value()) {
      ScheduleBackgroundTask(*next_delay);
    }
  }

  void ScheduleBackgroundTask(base::TimeDelta delay) {
    background_task::BackgroundTaskScheduler* scheduler =
        GetBackgroundTaskScheduler();
    if (!scheduler) {
      return;
    }
    const base::TimeDelta clamped_delay = std::max(delay, base::TimeDelta());
    background_task::OneOffInfo one_off;
    one_off.window_start_time_ms = clamped_delay.InMilliseconds();
    one_off.window_end_time_ms =
        (clamped_delay + kAndroidBackgroundTaskWindow).InMilliseconds();
    one_off.expires_after_window_end_time = true;

    background_task::TaskInfo task_info(
        background_task::TaskIds::GLIC_NETWORK_WARMUP_JOB_ID, one_off);
    task_info.network_type =
        allow_cellular_ ? background_task::TaskInfo::NetworkType::ANY
                        : background_task::TaskInfo::NetworkType::UNMETERED;
    task_info.is_persisted = true;
    task_info.update_current = true;
    if (scheduler->Schedule(task_info)) {
      bts_task_scheduled_ = true;
    }
  }

  void CancelBackgroundTask() {
    if (!bts_task_scheduled_) {
      return;
    }
    bts_task_scheduled_ = false;
    background_task::BackgroundTaskScheduler* scheduler =
        GetBackgroundTaskScheduler();
    if (!scheduler) {
      return;
    }
    scheduler->Cancel(background_task::TaskIds::GLIC_NETWORK_WARMUP_JOB_ID);
  }

  const bool allow_cellular_;
  base::RepeatingCallback<void(base::OnceClosure)> on_run_;
  base::RepeatingClosure on_cancel_;
  base::OneShotTimer timer_;
  bool bts_task_scheduled_ = false;
  background_task::TaskFinishedCallback active_bts_callback_;
  std::optional<base::TimeDelta> pending_bts_delay_;
  base::WeakPtrFactory<AndroidWarmupScheduler> weak_ptr_factory_{this};
};
#else
class TimerWarmupScheduler : public GlicNetworkWarmupScheduler {
 public:
  explicit TimerWarmupScheduler(
      base::RepeatingCallback<void(base::OnceClosure)> on_run)
      : on_run_(std::move(on_run)) {}
  ~TimerWarmupScheduler() override = default;

  void Schedule(base::TimeDelta delay,
                bool /*persist_across_restarts*/) override {
    timer_.Start(FROM_HERE, delay,
                 base::BindOnce(&TimerWarmupScheduler::OnTimerFired,
                                base::Unretained(this)));
  }

  void Cancel() override { timer_.Stop(); }

 private:
  void OnTimerFired() { on_run_.Run(base::OnceClosure()); }

  base::RepeatingCallback<void(base::OnceClosure)> on_run_;
  base::OneShotTimer timer_;
};
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace

#if BUILDFLAG(IS_ANDROID)
// static
void GlicNetworkWarmupScheduler::SetBackgroundTaskSchedulerForTesting(
    background_task::BackgroundTaskScheduler* scheduler) {
  g_background_task_scheduler_for_testing = scheduler;
}

void GlicNetworkWarmupScheduler::OnBackgroundTaskStarted(
    background_task::TaskFinishedCallback callback) {
  std::move(callback).Run(/*needs_reschedule=*/false);
}

bool GlicNetworkWarmupScheduler::OnBackgroundTaskStopped() {
  return false;
}

base::WeakPtr<GlicNetworkWarmupScheduler>
GlicNetworkWarmupScheduler::GetWeakPtr() {
  return nullptr;
}

GlicNetworkWarmupBackgroundTask::GlicNetworkWarmupBackgroundTask()
    : GlicNetworkWarmupBackgroundTask(
          base::BindRepeating(&DefaultLookupScheduler)) {}

GlicNetworkWarmupBackgroundTask::GlicNetworkWarmupBackgroundTask(
    SchedulerLookupCallback scheduler_lookup_for_testing)
    : scheduler_lookup_(std::move(scheduler_lookup_for_testing)) {}

GlicNetworkWarmupBackgroundTask::~GlicNetworkWarmupBackgroundTask() = default;

void GlicNetworkWarmupBackgroundTask::OnStartTaskInReducedMode(
    const background_task::TaskParameters& task_params,
    background_task::TaskFinishedCallback callback,
    SimpleFactoryKey* key) {
  callback_ = std::move(callback);
}

void GlicNetworkWarmupBackgroundTask::OnStartTaskWithFullBrowser(
    const background_task::TaskParameters& task_params,
    background_task::TaskFinishedCallback callback,
    content::BrowserContext* browser_context) {
  Run(std::move(callback), browser_context);
}

void GlicNetworkWarmupBackgroundTask::OnFullBrowserLoaded(
    content::BrowserContext* browser_context) {
  if (callback_) {
    Run(std::move(callback_), browser_context);
  }
}

bool GlicNetworkWarmupBackgroundTask::OnStopTask(
    const background_task::TaskParameters& task_params) {
  callback_.Reset();
  if (scheduler_) {
    const bool needs_reschedule = scheduler_->OnBackgroundTaskStopped();
    scheduler_.reset();
    return needs_reschedule;
  }
  return true;
}

void GlicNetworkWarmupBackgroundTask::Run(
    background_task::TaskFinishedCallback callback,
    content::BrowserContext* browser_context) {
  // Note: `callback` (and `OnBackgroundTaskStarted`, if it finishes
  // synchronously) may destroy `ProxyNativeTask` and `this`, so each invocation
  // must remain the tail call.
  Profile* profile = Profile::FromBrowserContext(browser_context);
  if (!profile ||
      !GetGlicProviderSpec(profile).GetNetworkWarmupFeatureParams().enabled) {
    std::move(callback).Run(/*needs_reschedule=*/false);
    return;
  }
  GlicNetworkWarmupScheduler* scheduler = scheduler_lookup_.Run(profile);
  if (!scheduler) {
    std::move(callback).Run(/*needs_reschedule=*/false);
    return;
  }
  scheduler_ = scheduler->GetWeakPtr();
  scheduler->OnBackgroundTaskStarted(std::move(callback));
}
#endif  // BUILDFLAG(IS_ANDROID)

// static
std::unique_ptr<GlicNetworkWarmupScheduler> GlicNetworkWarmupScheduler::Create(
    bool allow_cellular,
    base::RepeatingCallback<void(base::OnceClosure on_finished)> on_run,
    base::RepeatingClosure on_cancel) {
#if BUILDFLAG(IS_ANDROID)
  return std::make_unique<AndroidWarmupScheduler>(
      allow_cellular, std::move(on_run), std::move(on_cancel));
#else
  return std::make_unique<TimerWarmupScheduler>(std::move(on_run));
#endif
}

}  // namespace glic
