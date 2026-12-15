// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TASK_MANAGER_TEST_NULL_TASK_MANAGER_CLIENT_H_
#define COMPONENTS_TASK_MANAGER_TEST_NULL_TASK_MANAGER_CLIENT_H_

#include <memory>
#include <string>
#include <vector>

#include "build/build_config.h"
#include "components/task_manager/task_manager_client.h"

namespace task_manager {

// A TaskManagerClient with no task providers, empty names and no favicons.
// Lets tests run the task manager and its tasks without an embedder.
class NullTaskManagerClient : public TaskManagerClient {
 public:
  NullTaskManagerClient();
  NullTaskManagerClient(const NullTaskManagerClient&) = delete;
  NullTaskManagerClient& operator=(const NullTaskManagerClient&) = delete;
  ~NullTaskManagerClient() override;

  // TaskManagerClient:
  std::vector<std::unique_ptr<TaskProvider>> CreateTaskProviders() override;
  std::u16string GetProfileName(
      content::BrowserContext& browser_context) override;
  std::u16string GetSiteDisplayName(content::BrowserContext& browser_context,
                                    const GURL& site_url) override;
  std::unique_ptr<TaskFaviconWatcher> WatchFavicon(
      content::WebContents& web_contents,
      base::RepeatingClosure on_changed) override;
#if BUILDFLAG(IS_WIN)
  base::FilePath GetBrowserProcessExecutableName() const override;
#endif
};

}  // namespace task_manager

#endif  // COMPONENTS_TASK_MANAGER_TEST_NULL_TASK_MANAGER_CLIENT_H_
