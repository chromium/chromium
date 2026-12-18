// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WINDOW_CLOSE_DOWNLOAD_CLOSE_HELPER_H_
#define CHROME_BROWSER_UI_WINDOW_CLOSE_DOWNLOAD_CLOSE_HELPER_H_

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/download_close_type.h"

class BrowserWindowInterface;

// Encapsulates the state and logic for warning the user when closing a browser
// window would interrupt in-progress downloads.
class DownloadCloseHelper {
 public:
  // Represents the result of the user being warned before closing the browser.
  // See WarnBeforeClosingCallback and MaybeWarnBeforeClosing() below.
  enum class WarnBeforeClosingResult { kOkToClose, kDoNotClose };

  // Callback that receives the result of a user being warned about closing a
  // browser window (for example, if closing the window would interrupt a
  // download). The parameter is whether the close should proceed.
  using WarnBeforeClosingCallback =
      base::OnceCallback<void(WarnBeforeClosingResult)>;

  explicit DownloadCloseHelper(BrowserWindowInterface* browser);
  DownloadCloseHelper(const DownloadCloseHelper&) = delete;
  DownloadCloseHelper& operator=(const DownloadCloseHelper&) = delete;
  ~DownloadCloseHelper();

  // Displays any necessary warnings to the user on taking an action that might
  // close the browser (for example, warning if there are downloads in progress
  // that would be interrupted).
  //
  // If `force_skip_warning` is true or no warnings are needed, the method
  // returns kOkToClose, indicating that the close can proceed immediately, and
  // the callback is not called. If the method returns kDoNotClose, closing
  // should be handled by `warn_callback` (and then only if the callback
  // receives the kOkToClose value).
  WarnBeforeClosingResult MaybeWarnBeforeClosing(
      bool force_skip_warning,
      WarnBeforeClosingCallback warn_callback);

  // Indicates whether or not this browser window can be closed, or
  // would be blocked by in-progress downloads.
  // If executing downloads would be cancelled by this window close,
  // then |*num_downloads_blocking| is updated with how many downloads
  // would be canceled if the close continued.
  DownloadCloseType OkToCloseWithInProgressDownloads(
      int* num_downloads_blocking) const;

  // Called when the window is closing to check if potential in-progress
  // downloads should prevent it from closing.
  // Returns true if the window can close, false otherwise.
  bool CanCloseWithInProgressDownloads();

  // Marks in-progress downloads as already confirmed for multi-window shutdown
  // (where `BrowserCloseManager` owns the browser-wide download confirmation
  // prompt), so per-window close checks do not prompt again.
  void MarkConfirmedForShutdown();

  // Resets the download confirmation state back to unprompted (for example,
  // when multi-window shutdown is canceled), so subsequent window closes will
  // prompt again if downloads are in progress.
  void ResetConfirmationState();

  // Returns true if the download confirmation dialog is currently open and
  // awaiting a user response.
  bool is_waiting_for_response() const {
    return cancel_download_confirmation_state_ ==
           CancelDownloadConfirmationState::kWaitingForResponse;
  }

 private:
  enum class CancelDownloadConfirmationState {
    kNotPrompted,         // We have not asked the user.
    kWaitingForResponse,  // We have asked the user and have not received a
                          // response yet.
    kResponseReceived     // The user was prompted and made a decision already.
  };

  // Called when the user has decided whether to proceed or not with the browser
  // closure. |cancel_downloads| is true if the downloads should be canceled
  // and the browser closed, false if the browser should stay open and the
  // downloads running.
  void InProgressDownloadResponse(bool cancel_downloads);

  const raw_ptr<BrowserWindowInterface> browser_;

  // State used to figure-out whether we should prompt the user for confirmation
  // when the browser is closed with in-progress downloads.
  CancelDownloadConfirmationState cancel_download_confirmation_state_ =
      CancelDownloadConfirmationState::kNotPrompted;

  WarnBeforeClosingCallback warn_before_closing_callback_;

  base::WeakPtrFactory<DownloadCloseHelper> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_WINDOW_CLOSE_DOWNLOAD_CLOSE_HELPER_H_
