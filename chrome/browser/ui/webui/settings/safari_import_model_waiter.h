// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SAFARI_IMPORT_MODEL_WAITER_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SAFARI_IMPORT_MODEL_WAITER_H_

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "components/reading_list/core/reading_list_model.h"
#include "components/reading_list/core/reading_list_model_observer.h"

namespace bookmarks {
class BookmarkModel;
}  // namespace bookmarks

namespace settings {

// Waits until the models which an import from Safari writes to are loaded, as
// they can't be modified before. Destroying this object cancels the wait.
class SafariImportModelWaiter : public ReadingListModelObserver {
 public:
  // How long to wait for the Reading List. Unlike bookmarks, which are empty if
  // they can't be read from disk, it never finishes loading if that fails.
  static constexpr base::TimeDelta kReadingListTimeout = base::Seconds(10);

  // Called with whether the Reading List can be modified: false if it was
  // waited for, and didn't load in time.
  using ReadyCallback = base::OnceCallback<void(bool reading_list_ready)>;

  // Starts waiting for the models which are not null. They must outlive this
  // object. `callback` is always called asynchronously.
  SafariImportModelWaiter(bookmarks::BookmarkModel* bookmark_model,
                          ReadingListModel* reading_list_model,
                          ReadyCallback callback);

  SafariImportModelWaiter(const SafariImportModelWaiter&) = delete;
  SafariImportModelWaiter& operator=(const SafariImportModelWaiter&) = delete;

  ~SafariImportModelWaiter() override;

 private:
  // ReadingListModelObserver:
  void ReadingListModelLoaded(const ReadingListModel* model) override;

  void OnBookmarkModelLoaded();
  void OnReadingListTimeout();

  // Schedules the call to `callback_` if no model is waited for any more.
  void ScheduleCallbackIfReady();
  void RunCallback();

  ReadyCallback callback_;

  bool waiting_for_bookmarks_ = false;
  bool reading_list_ready_ = true;

  // Observes the Reading List for as long as it is waited for.
  base::ScopedObservation<ReadingListModel, ReadingListModelObserver>
      reading_list_observation_{this};
  base::OneShotTimer reading_list_timer_;

  base::WeakPtrFactory<SafariImportModelWaiter> weak_ptr_factory_{this};
};

}  // namespace settings

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SAFARI_IMPORT_MODEL_WAITER_H_
