// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/v2/launchpad/launchpad_page_handler.h"

#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "chrome/browser/launchpad/launchpad_service.h"
#include "chrome/browser/launchpad/launchpad_service_factory.h"
#include "chrome/browser/launchpad/launchpad_task.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"

LaunchpadPageHandler::LaunchpadPageHandler(
    mojo::PendingReceiver<launchpad::mojom::PageHandler> pending_page_handler,
    mojo::PendingRemote<launchpad::mojom::Page> pending_page,
    content::WebContents* web_contents)
    : profile_(CHECK_DEREF(Profile::FromBrowserContext(
          CHECK_DEREF(web_contents).GetBrowserContext()))),
      page_(std::move(pending_page)),
      page_handler_(this, std::move(pending_page_handler)) {
  CHECK(page_.is_bound());
}

LaunchpadPageHandler::~LaunchpadPageHandler() = default;

void LaunchpadPageHandler::GetTasks(GetTasksCallback callback) {
  launchpad::LaunchpadService* service =
      LaunchpadServiceFactory::GetForProfile(&profile_.get());
  if (!service) {
    std::move(callback).Run({}, launchpad::TasksGenerationMetadata());
    return;
  }

  const launchpad::TasksGenerationMetadata metadata =
      service->GetGenerationMetadata();
  service->GetAllTasks(base::BindOnce(
      [](GetTasksCallback callback, launchpad::TasksGenerationMetadata metadata,
         std::vector<launchpad::LaunchpadTask> tasks) {
        std::move(callback).Run(std::move(tasks), std::move(metadata));
      },
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          std::move(callback), std::vector<launchpad::LaunchpadTask>(),
          metadata),
      metadata));
}
