// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TASK_MANAGER_CHROME_TASK_MANAGER_CLIENT_H_
#define CHROME_BROWSER_TASK_MANAGER_CHROME_TASK_MANAGER_CLIENT_H_

#include <memory>
#include <string>
#include <vector>

#include "build/build_config.h"
#include "components/task_manager/task_manager_client.h"

namespace task_manager {

// Chrome's TaskManagerClient. Supplies Chrome's task providers to the task
// manager in //components/task_manager. Owned by ChromeBrowserMainParts.
class ChromeTaskManagerClient : public TaskManagerClient {
 public:
  ChromeTaskManagerClient();
  ChromeTaskManagerClient(const ChromeTaskManagerClient&) = delete;
  ChromeTaskManagerClient& operator=(const ChromeTaskManagerClient&) = delete;
  ~ChromeTaskManagerClient() override;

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

#endif  // CHROME_BROWSER_TASK_MANAGER_CHROME_TASK_MANAGER_CLIENT_H_
