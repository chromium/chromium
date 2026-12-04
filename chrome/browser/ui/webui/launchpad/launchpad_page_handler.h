// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_LAUNCHPAD_LAUNCHPAD_PAGE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_LAUNCHPAD_LAUNCHPAD_PAGE_HANDLER_H_

#include <memory>
#include <string>
#include <vector>

#include "base/memory/raw_ref.h"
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
      content::WebContents* web_contents);
  LaunchpadPageHandler(const LaunchpadPageHandler&) = delete;
  LaunchpadPageHandler& operator=(const LaunchpadPageHandler&) = delete;
  ~LaunchpadPageHandler() override;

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

  const raw_ref<content::WebContents> web_contents_;
  const raw_ref<Profile> profile_;
  mojo::Remote<launchpad::mojom::Page> page_;
  mojo::Receiver<launchpad::mojom::PageHandler> page_handler_;
  // Declared last so the observation unregisters before `page_` is destroyed.
  std::unique_ptr<ServiceObserver> service_observer_;
};

#endif  // CHROME_BROWSER_UI_WEBUI_LAUNCHPAD_LAUNCHPAD_PAGE_HANDLER_H_
