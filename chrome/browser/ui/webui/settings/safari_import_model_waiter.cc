// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/safari_import_model_waiter.h"

#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_model_load_waiter.h"

namespace settings {

SafariImportModelWaiter::SafariImportModelWaiter(
    bookmarks::BookmarkModel* bookmark_model,
    ReadingListModel* reading_list_model,
    ReadyCallback callback)
    : callback_(std::move(callback)) {
  CHECK(callback_);

  if (bookmark_model && !bookmark_model->loaded()) {
    waiting_for_bookmarks_ = true;
    bookmarks::ScheduleCallbackOnBookmarkModelLoad(
        *bookmark_model,
        base::BindOnce(&SafariImportModelWaiter::OnBookmarkModelLoaded,
                       weak_ptr_factory_.GetWeakPtr()));
  }

  if (reading_list_model && !reading_list_model->loaded()) {
    reading_list_observation_.Observe(reading_list_model);
    reading_list_timer_.Start(FROM_HERE, kReadingListTimeout, this,
                              &SafariImportModelWaiter::OnReadingListTimeout);
  }

  ScheduleCallbackIfReady();
}

SafariImportModelWaiter::~SafariImportModelWaiter() = default;

void SafariImportModelWaiter::ReadingListModelLoaded(
    const ReadingListModel* model) {
  reading_list_timer_.Stop();
  reading_list_observation_.Reset();
  ScheduleCallbackIfReady();
}

void SafariImportModelWaiter::OnBookmarkModelLoaded() {
  waiting_for_bookmarks_ = false;
  ScheduleCallbackIfReady();
}

void SafariImportModelWaiter::OnReadingListTimeout() {
  reading_list_ready_ = false;
  reading_list_observation_.Reset();
  ScheduleCallbackIfReady();
}

void SafariImportModelWaiter::ScheduleCallbackIfReady() {
  if (waiting_for_bookmarks_ || reading_list_observation_.IsObserving()) {
    return;
  }

  // The models must not be modified while they notify their observers.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&SafariImportModelWaiter::RunCallback,
                                weak_ptr_factory_.GetWeakPtr()));
}

void SafariImportModelWaiter::RunCallback() {
  std::move(callback_).Run(reading_list_ready_);
}

}  // namespace settings
