// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PICTURE_IN_PICTURE_PICTURE_IN_PICTURE_WINDOW_MANAGER_UMA_HELPER_H_
#define CHROME_BROWSER_PICTURE_IN_PICTURE_PICTURE_IN_PICTURE_WINDOW_MANAGER_UMA_HELPER_H_

#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/time/clock.h"
#include "base/time/time.h"

namespace base {
class TickClock;
}  // namespace base

class PictureInPictureWindowManagerUmaHelper {
 public:
  // Attempts and outcomes reaching Document PiP validation in the navigator.
  // Earlier rejections, such as profile shutdown, are not recorded.
  //
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // LINT.IfChange(DocumentPipCreateResult)
  enum class DocumentPipCreateResult {
    // A request reached PiP-specific browser-navigation validation.
    kAttempt = 0,

    // The window's first successful compositor presentation was observed.
    kSuccess = 1,

    // The opener's URL is not allowed to open Document Picture-in-Picture.
    kUnsupportedOpenerUrl = 2,

    // There is no usable opener: no browser, a floating browser, no source
    // contents, the opener is a Picture-in-Picture child, or its profile
    // cannot create a browser window.
    kInvalidOpener = 3,

    // The child WebContents has no Picture-in-Picture window options.
    kMissingPipOptions = 4,

    // Entering Picture-in-Picture failed after validation: the manager did not
    // register the child, the Browser window could not be created, or the
    // standalone host already had a window open.
    kEnterRejected = 5,

    kMaxValue = kEnterRejected,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/media/enums.xml:DocumentPipCreateResult)

  PictureInPictureWindowManagerUmaHelper();
  ~PictureInPictureWindowManagerUmaHelper() = default;

  // Records the total time spent on a picture in picture window, regardless of
  // the Picture-in-Picture window type (document vs video) and the reason for
  // closing the window (UI interaction, returning back to opener tab, etc.).
  //
  // The resulting histogram is configured to allow analyzing closures that take
  // place within a short period of time, to account for user reaction time
  // (~273 ms).
  void MaybeRecordPictureInPictureChanged(bool is_picture_in_picture);

  void SetClockForTest(const base::TickClock* testing_clock);

  // Records an attempt or outcome for a request reaching Document PiP
  // validation.
  static void RecordDocumentPipCreateResult(DocumentPipCreateResult result);

 private:
  std::optional<base::TimeTicks> current_enter_pip_time_;
  raw_ptr<const base::TickClock> clock_ = nullptr;
};

#endif  // CHROME_BROWSER_PICTURE_IN_PICTURE_PICTURE_IN_PICTURE_WINDOW_MANAGER_UMA_HELPER_H_
