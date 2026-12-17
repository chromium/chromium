// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_LAUNCHPAD_LAUNCHPAD_PAGE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_LAUNCHPAD_LAUNCHPAD_PAGE_HANDLER_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/wall_clock_timer.h"
#include "chrome/browser/launchpad/launchpad_task.h"
#include "chrome/browser/launchpad/mojom/launchpad.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

class GURL;
class Profile;

namespace content {
class WebContents;
}  // namespace content

// Browser-side Mojo handler shared by trusted Launchpad WebUIs (e.g., NTP
// Launchpad widget and Context Hub). Wraps `launchpad::LaunchpadService` to
// serve/update tasks and generation metadata, push `launchpad::mojom::Page`
// observer updates, invoke agentic task actuation, and handle safe tab-group
// opening.
class LaunchpadPageHandler : public launchpad::mojom::PageHandler {
 public:
  LaunchpadPageHandler(
      mojo::PendingReceiver<launchpad::mojom::PageHandler> pending_page_handler,
      mojo::PendingRemote<launchpad::mojom::Page> pending_page,
      content::WebContents* web_contents,
      launchpad::TaskSurface surface);
  LaunchpadPageHandler(const LaunchpadPageHandler&) = delete;
  LaunchpadPageHandler& operator=(const LaunchpadPageHandler&) = delete;
  ~LaunchpadPageHandler() override;

  void FireDeadlineLabelTimerForTesting();

 private:
  class ServiceObserver;

  // launchpad::mojom::PageHandler:
  void GetTasks(GetTasksCallback callback) override;
  void GenerateTasks(GenerateTasksCallback callback) override;
  void UpdateTaskStatus(const std::string& task_id,
                        launchpad::LaunchpadTask::Status status,
                        UpdateTaskStatusCallback callback) override;
  void RunTask(const std::string& prompt, RunTaskCallback callback) override;
  void OpenUrlsInTabGroup(const std::string& group_label,
                          const std::vector<GURL>& urls,
                          OpenUrlsInTabGroupCallback callback) override;
  void SetTaskFeedback(const launchpad::TaskFeedback& feedback,
                       SetTaskFeedbackCallback callback) override;
  void DeleteTaskFeedback(const std::string& task_id,
                          DeleteTaskFeedbackCallback callback) override;
  void GetTaskFeedbacks(GetTaskFeedbacksCallback callback) override;

  void OnGetTasksCompleted(uint64_t epoch,
                           GetTasksCallback callback,
                           const std::vector<launchpad::LaunchpadTask>& tasks,
                           const launchpad::TasksGenerationMetadata& metadata);
  void HandleServiceTasksChanged(std::vector<launchpad::LaunchpadTask> tasks);
  void PopulateLabelsAndScheduleTimer(
      std::vector<launchpad::LaunchpadTask>& tasks,
      base::Time now);
  void ScheduleDeadlineLabelTimer(base::Time now);
  void OnDeadlineLabelTimerFired();

  const raw_ref<content::WebContents> web_contents_;
  const raw_ref<Profile> profile_;
  const launchpad::TaskSurface surface_;
  mojo::Remote<launchpad::mojom::Page> page_;
  mojo::Receiver<launchpad::mojom::PageHandler> page_handler_;
  std::vector<launchpad::LaunchpadTask> last_tasks_;
  // Incremented whenever `HandleServiceTasksChanged()` updates `last_tasks_` so
  // an in-flight `GetTasks()` response cannot overwrite newer tasks.
  uint64_t tasks_epoch_ = 0;
  base::WallClockTimer deadline_label_timer_;
  // Target fire time for `deadline_label_timer_`, or `base::Time()`
  // (`is_null()`) when no label refresh is scheduled.
  base::Time next_deadline_label_update_;
  // Declared last so the observation unregisters before `page_` is destroyed.
  std::unique_ptr<ServiceObserver> service_observer_;
  base::WeakPtrFactory<LaunchpadPageHandler> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_WEBUI_LAUNCHPAD_LAUNCHPAD_PAGE_HANDLER_H_
