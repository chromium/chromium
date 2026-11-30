// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/download_task_util.h"

#import <utility>

#import "base/check.h"
#import "ios/web/public/download/download_task.h"

void CancelAndClearDownloadTasks(std::set<std::unique_ptr<web::DownloadTask>,
                                          base::UniquePtrComparator>* tasks,
                                 web::DownloadTaskObserver* observer) {
  CHECK(tasks);
  CHECK(observer);
  auto pending_tasks = std::exchange(*tasks, {});
  for (auto& task : pending_tasks) {
    task->RemoveObserver(observer);
  }
  for (auto& task : pending_tasks) {
    if (!task->IsDone()) {
      task->Cancel();
    }
  }
}
