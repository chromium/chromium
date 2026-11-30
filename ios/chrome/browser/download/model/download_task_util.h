// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_DOWNLOAD_MODEL_DOWNLOAD_TASK_UTIL_H_
#define IOS_CHROME_BROWSER_DOWNLOAD_MODEL_DOWNLOAD_TASK_UTIL_H_

#import <memory>
#import <set>

#import "base/containers/unique_ptr_adapters.h"

namespace web {
class DownloadTask;
class DownloadTaskObserver;
}  // namespace web

// Detaches `observer` from every task in `tasks`, clears `tasks`, and cancels
// any unfinished tasks. Moving tasks out and detaching `observer` from all
// tasks before calling `Cancel()` prevents synchronous `OnDownloadUpdated()`
// notifications from re-entrantly mutating `tasks` or observing dangling
// registrations.
void CancelAndClearDownloadTasks(std::set<std::unique_ptr<web::DownloadTask>,
                                          base::UniquePtrComparator>* tasks,
                                 web::DownloadTaskObserver* observer);

#endif  // IOS_CHROME_BROWSER_DOWNLOAD_MODEL_DOWNLOAD_TASK_UTIL_H_
