// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TASK_MANAGER_PROVIDERS_BROWSER_PROCESS_TASK_PROVIDER_H_
#define COMPONENTS_TASK_MANAGER_PROVIDERS_BROWSER_PROCESS_TASK_PROVIDER_H_

#include "components/task_manager/providers/browser_process_task.h"
#include "components/task_manager/task_provider.h"
#include "ui/gfx/image/image_skia.h"

namespace task_manager {

// This provides the browser process task which lives as long as the browser
// lives.
class BrowserProcessTaskProvider : public TaskProvider {
 public:
  // `icon` is shown for the browser process task; typically the embedder's
  // product logo.
  explicit BrowserProcessTaskProvider(
      const gfx::ImageSkia& icon = gfx::ImageSkia());
  BrowserProcessTaskProvider(const BrowserProcessTaskProvider&) = delete;
  BrowserProcessTaskProvider& operator=(const BrowserProcessTaskProvider&) =
      delete;
  ~BrowserProcessTaskProvider() override;

  // task_manager::TaskProvider:
  Task* GetTaskOfUrlRequest(int child_id, int route_id) override;

 private:
  // task_manager::TaskProvider:
  void StartUpdating() override;
  void StopUpdating() override;

  // This is the task that represents the one and only main browser process. It
  // lives as long as the browser lives.
  BrowserProcessTask browser_process_task_;
};

}  // namespace task_manager

#endif  // COMPONENTS_TASK_MANAGER_PROVIDERS_BROWSER_PROCESS_TASK_PROVIDER_H_
