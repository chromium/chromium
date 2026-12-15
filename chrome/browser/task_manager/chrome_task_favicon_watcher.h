// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TASK_MANAGER_CHROME_TASK_FAVICON_WATCHER_H_
#define CHROME_BROWSER_TASK_MANAGER_CHROME_TASK_FAVICON_WATCHER_H_

#include <optional>
#include <utility>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "components/favicon/core/favicon_driver.h"
#include "components/favicon/core/favicon_driver_observer.h"
#include "components/task_manager/task_favicon_watcher.h"
#include "ui/gfx/image/image_skia.h"

namespace content {
class NavigationEntry;
class WebContents;
}  // namespace content

namespace task_manager {

// Follows the favicon of a WebContents through its ContentFaviconDriver.
class ChromeTaskFaviconWatcher : public TaskFaviconWatcher,
                                 public favicon::FaviconDriverObserver {
 public:
  ChromeTaskFaviconWatcher(content::WebContents& web_contents,
                           base::RepeatingClosure on_changed);
  ChromeTaskFaviconWatcher(const ChromeTaskFaviconWatcher&) = delete;
  ChromeTaskFaviconWatcher& operator=(const ChromeTaskFaviconWatcher&) = delete;
  ~ChromeTaskFaviconWatcher() override;

  // TaskFaviconWatcher:
  Favicon GetFavicon() override;

  // favicon::FaviconDriverObserver:
  void OnFaviconUpdated(favicon::FaviconDriver* favicon_driver,
                        NotificationIconType notification_icon_type,
                        const GURL& icon_url,
                        bool icon_url_changed,
                        const gfx::Image& image) override;

 private:
  gfx::ImageSkia GetImage(content::NavigationEntry* entry);

  const raw_ref<content::WebContents> web_contents_;
  const base::RepeatingClosure on_changed_;
#if BUILDFLAG(IS_ANDROID)
  // The largest favicon reported by the driver, and the unique ID of the
  // navigation entry it belongs to.
  std::optional<std::pair<int, gfx::ImageSkia>> largest_favicon_;
#endif  // BUILDFLAG(IS_ANDROID)
  base::ScopedObservation<favicon::FaviconDriver,
                          favicon::FaviconDriverObserver>
      favicon_driver_observation_{this};
};

}  // namespace task_manager

#endif  // CHROME_BROWSER_TASK_MANAGER_CHROME_TASK_FAVICON_WATCHER_H_
