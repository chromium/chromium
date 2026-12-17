// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/launchpad/launchpad_page_handler.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_is_test.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "chrome/browser/launchpad/launchpad_service.h"
#include "chrome/browser/launchpad/launchpad_service_factory.h"
#include "chrome/browser/launchpad/launchpad_task.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/launchpad/launchpad_deadline_formatter.h"
#include "chrome/browser/ui/webui/launchpad/launchpad_tab_group_sync_observer.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

class LaunchpadPageHandler::ServiceObserver
    : public launchpad::LaunchpadService::Observer {
 public:
  ServiceObserver(launchpad::LaunchpadService* service,
                  LaunchpadPageHandler* handler,
                  mojo::Remote<launchpad::mojom::Page>* page)
      : handler_(CHECK_DEREF(handler)), page_(CHECK_DEREF(page)) {
    observation_.Observe(service);
  }
  ServiceObserver(const ServiceObserver&) = delete;
  ServiceObserver& operator=(const ServiceObserver&) = delete;
  ~ServiceObserver() override = default;

  // launchpad::LaunchpadService::Observer:
  void OnTasksChanged(
      base::span<const launchpad::LaunchpadTask> tasks) override {
    handler_->HandleServiceTasksChanged(base::ToVector(tasks));
  }

  void OnTasksGenerationStateChanged(
      const launchpad::TasksGenerationMetadata& metadata) override {
    (*page_)->OnTasksGenerationStateChanged(metadata);
  }

  void OnTaskFeedbacksChanged(
      base::span<const launchpad::TaskFeedback> feedbacks) override {
    (*page_)->OnTaskFeedbacksChanged(base::ToVector(feedbacks));
  }

 private:
  const raw_ref<LaunchpadPageHandler> handler_;
  const raw_ref<mojo::Remote<launchpad::mojom::Page>> page_;
  base::ScopedObservation<launchpad::LaunchpadService,
                          launchpad::LaunchpadService::Observer>
      observation_{this};
};

LaunchpadPageHandler::LaunchpadPageHandler(
    mojo::PendingReceiver<launchpad::mojom::PageHandler> pending_page_handler,
    mojo::PendingRemote<launchpad::mojom::Page> pending_page,
    content::WebContents* web_contents,
    launchpad::TaskSurface surface)
    : web_contents_(CHECK_DEREF(web_contents)),
      profile_(CHECK_DEREF(
          Profile::FromBrowserContext(web_contents_->GetBrowserContext()))),
      surface_(surface),
      page_(std::move(pending_page)),
      page_handler_(this, std::move(pending_page_handler)) {
  CHECK(surface_ != launchpad::TaskSurface::kUnknown);
  CHECK(page_.is_bound());
  if (launchpad::LaunchpadService* service =
          LaunchpadServiceFactory::GetForProfile(&profile_.get())) {
    service_observer_ =
        std::make_unique<ServiceObserver>(service, this, &page_);
  }
}

LaunchpadPageHandler::~LaunchpadPageHandler() = default;

void LaunchpadPageHandler::GetTasks(GetTasksCallback callback) {
  launchpad::LaunchpadService* service =
      LaunchpadServiceFactory::GetForProfile(&profile_.get());
  if (!service) {
    std::move(callback).Run({}, launchpad::TasksGenerationMetadata());
    return;
  }

  service->GetAllTasksWithMetadata(base::BindOnce(
      &LaunchpadPageHandler::OnGetTasksCompleted, weak_factory_.GetWeakPtr(),
      tasks_epoch_,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          std::move(callback), std::vector<launchpad::LaunchpadTask>(),
          launchpad::TasksGenerationMetadata())));
}

void LaunchpadPageHandler::OnGetTasksCompleted(
    uint64_t epoch,
    GetTasksCallback callback,
    const std::vector<launchpad::LaunchpadTask>& tasks,
    const launchpad::TasksGenerationMetadata& metadata) {
  const base::Time now = base::Time::Now();
  std::vector<launchpad::LaunchpadTask> filtered_tasks = tasks;
  launchpad::FilterTasksForSurface(filtered_tasks, surface_);
  if (epoch == tasks_epoch_) {
    last_tasks_ = std::move(filtered_tasks);
    PopulateLabelsAndScheduleTimer(last_tasks_, now);
    std::move(callback).Run(last_tasks_, metadata);
    return;
  }
  launchpad::PopulateDeadlineLabels(filtered_tasks, now);
  std::move(callback).Run(std::move(filtered_tasks), metadata);
}

void LaunchpadPageHandler::HandleServiceTasksChanged(
    std::vector<launchpad::LaunchpadTask> tasks) {
  ++tasks_epoch_;
  const base::Time now = base::Time::Now();
  launchpad::FilterTasksForSurface(tasks, surface_);
  // TODO(crbug.com/597081630): Skip notifying `page_->OnTasksChanged()` when
  // the filtered and deadline-labeled task list is unchanged from `last_tasks_`
  // (e.g., when only tasks for another surface changed).
  last_tasks_ = std::move(tasks);
  PopulateLabelsAndScheduleTimer(last_tasks_, now);
  page_->OnTasksChanged(last_tasks_);
}

void LaunchpadPageHandler::PopulateLabelsAndScheduleTimer(
    std::vector<launchpad::LaunchpadTask>& tasks,
    base::Time now) {
  launchpad::PopulateDeadlineLabels(tasks, now);
  ScheduleDeadlineLabelTimer(now);
}

void LaunchpadPageHandler::ScheduleDeadlineLabelTimer(base::Time now) {
  std::optional<base::Time> earliest_update =
      launchpad::GetEarliestActiveDeadlineTime(
          last_tasks_, &launchpad::GetNextDeadlineLabelUpdateTime, now);
  if (!earliest_update.has_value()) {
    deadline_label_timer_.Stop();
    next_deadline_label_update_ = base::Time();
    return;
  }
  next_deadline_label_update_ = *earliest_update;
  deadline_label_timer_.Start(
      FROM_HERE, *earliest_update,
      base::BindOnce(&LaunchpadPageHandler::OnDeadlineLabelTimerFired,
                     weak_factory_.GetWeakPtr()));
}

void LaunchpadPageHandler::OnDeadlineLabelTimerFired() {
  const base::Time now = base::Time::Now();
  if (next_deadline_label_update_.is_null() ||
      now < next_deadline_label_update_) {
    ScheduleDeadlineLabelTimer(now);
    return;
  }
  const size_t previous_count = last_tasks_.size();
  launchpad::FilterExpiredTasks(last_tasks_, now);
  const bool tasks_expired = last_tasks_.size() != previous_count;

  const std::vector<std::string> previous_labels =
      base::ToVector(last_tasks_, &launchpad::LaunchpadTask::deadline_label);

  PopulateLabelsAndScheduleTimer(last_tasks_, now);

  const bool labels_changed =
      !std::ranges::equal(last_tasks_, previous_labels, {},
                          &launchpad::LaunchpadTask::deadline_label);
  if (tasks_expired || labels_changed) {
    page_->OnTasksChanged(last_tasks_);
  }
}

void LaunchpadPageHandler::FireDeadlineLabelTimerForTesting() {
  CHECK_IS_TEST();
  OnDeadlineLabelTimerFired();
}

void LaunchpadPageHandler::GenerateTasks(GenerateTasksCallback callback) {
  launchpad::LaunchpadService* service =
      LaunchpadServiceFactory::GetForProfile(&profile_.get());
  if (!service) {
    std::move(callback).Run(false);
    return;
  }

  service->GenerateTasks(base::BindOnce(
      [](GenerateTasksCallback callback,
         const std::optional<std::vector<launchpad::LaunchpadTask>>& tasks) {
        std::move(callback).Run(tasks.has_value());
      },
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(callback), false)));
}

void LaunchpadPageHandler::UpdateTaskStatus(
    const std::string& task_id,
    launchpad::LaunchpadTask::Status status,
    UpdateTaskStatusCallback callback) {
  if (task_id.empty()) {
    std::move(callback).Run(false);
    return;
  }

  launchpad::LaunchpadService* service =
      LaunchpadServiceFactory::GetForProfile(&profile_.get());
  if (!service) {
    std::move(callback).Run(false);
    return;
  }

  service->UpdateTaskStatus(
      task_id, status,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(callback), false));
}

void LaunchpadPageHandler::RunTask(const std::string& prompt,
                                   RunTaskCallback callback) {
  // TODO(crbug.com/585642152): Temporary until teamfood launch; replace the
  // renderer-supplied prompt with a task ID and construct the actuation prompt
  // browser-side from `LaunchpadService`.
  if (prompt.empty() ||
      prompt.size() > launchpad::mojom::kMaxRunTaskPromptLength) {
    std::move(callback).Run(false);
    return;
  }

  launchpad::LaunchpadService* service =
      LaunchpadServiceFactory::GetForProfile(&profile_.get());
  BrowserWindowInterface* browser_window =
      webui::GetBrowserWindowInterface(&web_contents_.get());
  if (!service || !browser_window) {
    std::move(callback).Run(false);
    return;
  }

  std::move(callback).Run(service->RunTask(prompt, browser_window));
}

void LaunchpadPageHandler::OpenUrlsInTabGroup(
    const std::string& group_label,
    const std::vector<GURL>& urls,
    OpenUrlsInTabGroupCallback callback) {
  // TODO(crbug.com/586296808): Share this tab-group opening helper with
  // `ContextHubTabProviderDesktop`.
  //
  // Source reference URLs can originate from browsing history and legitimately
  // carry non-HTTP(S) schemes (e.g. chrome:// or file://) that must be ignored
  // rather than reported as a bad message. Filter before capping so rejected
  // URLs do not count toward the limit.
  std::vector<GURL> web_urls;
  for (const GURL& url : urls) {
    if (web_urls.size() == launchpad::mojom::kMaxUrlsToOpenInTabGroup) {
      break;
    }
    if (url.is_valid() && url.SchemeIsHTTPOrHTTPS()) {
      web_urls.push_back(url);
    }
  }
  if (web_urls.empty()) {
    std::move(callback).Run(false);
    return;
  }

  BrowserWindowInterface* browser_window =
      webui::GetBrowserWindowInterface(&web_contents_.get());
  if (!browser_window) {
    std::move(callback).Run(false);
    return;
  }

  TabStripModel* tab_strip = browser_window->GetTabStripModel();
  if (!tab_strip || !tab_strip->SupportsTabGroups()) {
    std::move(callback).Run(false);
    return;
  }

  // Track opened WebContents by WeakPtr rather than raw tab indices, because
  // `OpenURL` may shift previously opened tabs (e.g., in Split View) and
  // `AddToNewGroup` may move tabs past an existing group. Use
  // `PAGE_TRANSITION_AUTO_BOOKMARK` so opened tabs append cleanly rather than
  // inheriting the active tab's group or split contiguity.
  std::vector<base::WeakPtr<content::WebContents>> opened_contents;
  opened_contents.reserve(web_urls.size());
  for (const GURL& url : web_urls) {
    content::WebContents* contents = browser_window->OpenURL(
        content::OpenURLParams::CreateBrowserInitiated(
            url, ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
            ui::PAGE_TRANSITION_AUTO_BOOKMARK),
        /*navigation_handle_callback=*/{});
    if (contents) {
      opened_contents.push_back(contents->GetWeakPtr());
    }
  }

  std::vector<int> tab_indices;
  tab_indices.reserve(opened_contents.size());
  for (const base::WeakPtr<content::WebContents>& contents : opened_contents) {
    if (!contents) {
      continue;
    }
    const int index = tab_strip->GetIndexOfWebContents(contents.get());
    if (index != TabStripModel::kNoTab) {
      tab_indices.push_back(index);
    }
  }
  std::ranges::sort(tab_indices);
  auto duplicate_range = std::ranges::unique(tab_indices);
  tab_indices.erase(duplicate_range.begin(), duplicate_range.end());

  if (tab_indices.empty()) {
    std::move(callback).Run(false);
    return;
  }

  const tab_groups::TabGroupId group_id = tab_strip->AddToNewGroup(tab_indices);
  const tab_groups::TabGroupVisualData visual_data(
      base::UTF8ToUTF16(base::TruncateUTF8ToByteSize(
          group_label, launchpad::mojom::kMaxTabGroupLabelLength)),
      tab_groups::TabGroupColorId::kBlue,
      /*is_collapsed=*/false);
  tab_strip->ChangeTabGroupVisuals(group_id, visual_data);

  // Tab groups created by Launchpad should not be pinned to the bookmarks bar.
  // If `TabGroupSyncService` has not finished initializing yet, `AddGroup()` is
  // queued and `GetGroup()` returns `std::nullopt`, so defer unpinning until
  // `OnInitialized()`.
  if (tab_groups::TabGroupSyncService* sync_service =
          tab_groups::TabGroupSyncServiceFactory::GetForProfile(
              &profile_.get())) {
    LaunchpadTabGroupSyncObserver::UnpinOrDefer(sync_service, group_id);
  }

  // Re-resolve the first opened tab after `AddToNewGroup` in case grouping
  // moved the tabs (e.g. out of an existing group).
  for (const base::WeakPtr<content::WebContents>& contents : opened_contents) {
    if (!contents) {
      continue;
    }
    const int index = tab_strip->GetIndexOfWebContents(contents.get());
    if (index != TabStripModel::kNoTab) {
      tab_strip->ActivateTabAt(index);
      break;
    }
  }
  if (ui::BaseWindow* window = browser_window->GetWindow()) {
    window->Show();
  }
  std::move(callback).Run(true);
}

void LaunchpadPageHandler::SetTaskFeedback(
    const launchpad::TaskFeedback& feedback,
    SetTaskFeedbackCallback callback) {
  launchpad::LaunchpadService* service =
      LaunchpadServiceFactory::GetForProfile(&profile_.get());
  if (!service) {
    std::move(callback).Run(false);
    return;
  }
  std::move(callback).Run(
      service->SetTaskFeedback(feedback.task_id, feedback.liked));
}

void LaunchpadPageHandler::DeleteTaskFeedback(
    const std::string& task_id,
    DeleteTaskFeedbackCallback callback) {
  if (!launchpad::IsValidTaskId(task_id)) {
    page_handler_.ReportBadMessage("Invalid task ID.");
    return;
  }
  launchpad::LaunchpadService* service =
      LaunchpadServiceFactory::GetForProfile(&profile_.get());
  if (!service) {
    std::move(callback).Run(false);
    return;
  }
  std::move(callback).Run(service->DeleteTaskFeedback(task_id));
}

void LaunchpadPageHandler::GetTaskFeedbacks(GetTaskFeedbacksCallback callback) {
  std::vector<launchpad::TaskFeedback> feedbacks;
  if (launchpad::LaunchpadService* service =
          LaunchpadServiceFactory::GetForProfile(&profile_.get())) {
    feedbacks = service->GetTaskFeedbacks();
  }
  std::move(callback).Run(std::move(feedbacks));
}
