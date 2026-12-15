// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TASK_MANAGER_TASK_FAVICON_WATCHER_H_
#define COMPONENTS_TASK_MANAGER_TASK_FAVICON_WATCHER_H_

#include "ui/gfx/image/image_skia.h"

namespace task_manager {

// Gives a task the favicon of a WebContents and tells it when the favicon
// changes. Created by TaskManagerClient::WatchFavicon(); the task owns it, and
// destroying it stops the change notifications.
class TaskFaviconWatcher {
 public:
  struct Favicon {
    gfx::ImageSkia image;
    // Whether the UI should recolor the image to keep it visible against the
    // background it is painted on (e.g. a default or internal page favicon).
    bool themify = false;
  };

  virtual ~TaskFaviconWatcher() = default;

  // Returns the current favicon. `image` is empty if there is none.
  virtual Favicon GetFavicon() = 0;
};

}  // namespace task_manager

#endif  // COMPONENTS_TASK_MANAGER_TASK_FAVICON_WATCHER_H_
