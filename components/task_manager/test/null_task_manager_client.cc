// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/task_manager/test/null_task_manager_client.h"

#include "base/functional/callback.h"
#include "components/task_manager/task_provider.h"
#include "url/gurl.h"

namespace task_manager {

namespace {

class NullTaskFaviconWatcher : public TaskFaviconWatcher {
 public:
  Favicon GetFavicon() override { return Favicon(); }
};

}  // namespace

NullTaskManagerClient::NullTaskManagerClient() = default;
NullTaskManagerClient::~NullTaskManagerClient() = default;

std::vector<std::unique_ptr<TaskProvider>>
NullTaskManagerClient::CreateTaskProviders() {
  return {};
}

std::u16string NullTaskManagerClient::GetProfileName(
    content::BrowserContext& browser_context) {
  return std::u16string();
}

std::u16string NullTaskManagerClient::GetSiteDisplayName(
    content::BrowserContext& browser_context,
    const GURL& site_url) {
  return std::u16string();
}

std::unique_ptr<TaskFaviconWatcher> NullTaskManagerClient::WatchFavicon(
    content::WebContents& web_contents,
    base::RepeatingClosure on_changed) {
  return std::make_unique<NullTaskFaviconWatcher>();
}

#if BUILDFLAG(IS_WIN)
base::FilePath NullTaskManagerClient::GetBrowserProcessExecutableName() const {
  return base::FilePath();
}
#endif

}  // namespace task_manager
