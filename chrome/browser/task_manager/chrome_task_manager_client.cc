// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/task_manager/chrome_task_manager_client.h"

#include <utility>

#include "chrome/browser/task_manager/providers/browser_process_task_provider.h"
#include "chrome/browser/task_manager/providers/child_process_task_provider.h"
#include "chrome/browser/task_manager/providers/fallback_task_provider.h"
#include "chrome/browser/task_manager/providers/render_process_host_task_provider.h"
#include "chrome/browser/task_manager/providers/spare_render_process_host_task_provider.h"
#include "chrome/browser/task_manager/providers/task_provider.h"
#include "chrome/browser/task_manager/providers/web_contents/web_contents_task_provider.h"
#include "chrome/browser/task_manager/providers/worker_task_provider.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/task_manager/providers/arc/arc_process_task_provider.h"
#include "chrome/browser/task_manager/providers/vm/vm_process_task_provider.h"
#include "chromeos/ash/experiences/arc/arc_util.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_WIN)
#include "chrome/common/chrome_constants.h"
#endif  // BUILDFLAG(IS_WIN)

namespace task_manager {

ChromeTaskManagerClient::ChromeTaskManagerClient() = default;
ChromeTaskManagerClient::~ChromeTaskManagerClient() = default;

std::vector<std::unique_ptr<TaskProvider>>
ChromeTaskManagerClient::CreateTaskProviders() {
  std::vector<std::unique_ptr<TaskProvider>> task_providers;
  task_providers.push_back(std::make_unique<BrowserProcessTaskProvider>());
  task_providers.push_back(std::make_unique<ChildProcessTaskProvider>());

  // Put all task providers for various types of RenderProcessHosts in this
  // section. All of them should be added as primary subproviders for the
  // FallbackTaskProvider, so that a fallback task can be shown for a renderer
  // process if no other provider is shown for it.
  std::vector<std::unique_ptr<TaskProvider>> primary_subproviders;

  primary_subproviders.push_back(
      std::make_unique<SpareRenderProcessHostTaskProvider>());
  primary_subproviders.push_back(std::make_unique<WorkerTaskProvider>());

  primary_subproviders.push_back(std::make_unique<WebContentsTaskProvider>());

  task_providers.push_back(std::make_unique<FallbackTaskProvider>(
      std::move(primary_subproviders),
      std::make_unique<RenderProcessHostTaskProvider>()));

#if BUILDFLAG(IS_CHROMEOS)
  if (arc::IsArcAvailable()) {
    task_providers.push_back(std::make_unique<ArcProcessTaskProvider>());
  }
  task_providers.push_back(std::make_unique<VmProcessTaskProvider>());
#endif  // BUILDFLAG(IS_CHROMEOS)

  return task_providers;
}

#if BUILDFLAG(IS_WIN)
base::FilePath ChromeTaskManagerClient::GetBrowserProcessExecutableName()
    const {
  return base::FilePath(chrome::kBrowserProcessExecutableName);
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace task_manager
