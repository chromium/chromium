// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TASK_MANAGER_TASK_MANAGER_CLIENT_H_
#define COMPONENTS_TASK_MANAGER_TASK_MANAGER_CLIENT_H_

#include <memory>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "build/build_config.h"
#include "components/task_manager/task_favicon_watcher.h"

class GURL;

namespace content {
class BrowserContext;
class WebContents;
}  // namespace content

namespace task_manager {

class TaskProvider;

// Lets the embedder supply the embedder-specific pieces of the task manager.
//
// Lifetime and threading:
// - There is at most one client per process. Creating it makes it the global
//   client, and destroying it unsets it.
// - The embedder creates the client at startup, before the task manager is
//   first created (TaskManagerImpl reads its providers only once), and
//   destroys it at shutdown, after the last task manager use.
// - All methods are called on the UI thread.
//
// Tests that need a client create one, typically a NullTaskManagerClient
// (components/task_manager:test_support).
class TaskManagerClient {
 public:
  // Returns the global client. It must exist.
  static TaskManagerClient& Get();

  TaskManagerClient(const TaskManagerClient&) = delete;
  TaskManagerClient& operator=(const TaskManagerClient&) = delete;
  virtual ~TaskManagerClient();

  // Returns the task providers the task manager should observe. Called once,
  // when the task manager is created.
  virtual std::vector<std::unique_ptr<TaskProvider>> CreateTaskProviders() = 0;

  // Returns the user-visible name of the profile/user behind `browser_context`,
  // or an empty string if there is none.
  virtual std::u16string GetProfileName(
      content::BrowserContext& browser_context) = 0;

  // Returns the name to show for a site, e.g. in subframe rows: the site URL
  // by default, or a more friendly name (e.g. an app or extension name).
  virtual std::u16string GetSiteDisplayName(
      content::BrowserContext& browser_context,
      const GURL& site_url) = 0;

  // Starts watching the favicon of `web_contents`. Never returns null.
  // `on_changed` runs whenever the favicon changes, until the returned watcher
  // is destroyed; read the new favicon with TaskFaviconWatcher::GetFavicon().
  // It never runs from within WatchFavicon(). The watcher must not outlive
  // `web_contents`.
  virtual std::unique_ptr<TaskFaviconWatcher> WatchFavicon(
      content::WebContents& web_contents,
      base::RepeatingClosure on_changed) = 0;

#if BUILDFLAG(IS_WIN)
  // Returns the executable name of the browser process, in addition to the
  // current executable, that the shared sampler should treat as the browser.
  virtual base::FilePath GetBrowserProcessExecutableName() const = 0;
#endif

 protected:
  TaskManagerClient();
};

}  // namespace task_manager

#endif  // COMPONENTS_TASK_MANAGER_TASK_MANAGER_CLIENT_H_
