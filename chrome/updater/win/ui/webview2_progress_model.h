// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_UPDATER_WIN_UI_WEBVIEW2_PROGRESS_MODEL_H_
#define CHROME_UPDATER_WIN_UI_WEBVIEW2_PROGRESS_MODEL_H_

#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "chrome/updater/app/app_install_progress.h"
#include "chrome/updater/win/ui/l10n_util.h"
#include "chrome/updater/win/ui/resources/updater_installer_strings.h"

namespace base {
class Time;
class TimeDelta;
class Version;
}  // namespace base

namespace updater::ui {

// Everything the WebView2 progress page shows. All strings are UTF-8 and
// already localized.
struct WebView2Presentation {
  friend bool operator==(const WebView2Presentation&,
                         const WebView2Presentation&) = default;

  // The status of the install, or the result of the install once
  // `is_complete` is true. Lines are separated by "\n".
  std::string status_text;

  // The title of the page and of its window.
  std::string title;

  // The BCP 47 language tag of the text, such as "en" or "pt-BR".
  std::string language;

  // True if the text is laid out right to left.
  bool is_rtl = false;

  // The labels of the cancel button, before and after the user clicks it.
  std::string cancel_text;
  std::string canceling_text;

  // The label of the button that closes the page once the install completes.
  std::string close_text;

  // The name of the app being installed. Empty until it is known.
  std::string app_name;

  // The position of the progress bar, between 0 and 100. Ignored if
  // `is_marquee` is true.
  int progress = 0;

  // True if the progress bar is indeterminate.
  bool is_marquee = true;

  // True once the install has completed, successfully or not. The page then
  // offers to close instead of to cancel.
  bool is_complete = false;

  // True while waiting for a locally requested cancellation to complete.
  bool is_canceling = false;
};

// Converts install progress notifications into the localized content that the
// WebView2 progress page shows (see `GetPresentation()`).
class WebView2ProgressModel final : public AppInstallProgress {
 public:
  // `on_changed` runs synchronously from each notification that changes the
  // content.
  explicit WebView2ProgressModel(base::RepeatingClosure on_changed);
  WebView2ProgressModel(const WebView2ProgressModel&) = delete;
  WebView2ProgressModel& operator=(const WebView2ProgressModel&) = delete;
  ~WebView2ProgressModel() override;

  // Sets the name of the app bundle, which appears in the title. Does not run
  // `on_changed`.
  void set_bundle_name(const std::u16string& bundle_name) {
    bundle_name_ = bundle_name;
  }

  // Returns the content for the current state of the install.
  WebView2Presentation GetPresentation() const;

  // Returns true once `OnComplete()` has been called.
  bool is_complete() const { return state_.complete; }

  // Records a local cancellation request and notifies the window once.
  void SetCanceling();

  // True while waiting for completion after a local cancellation request.
  bool is_canceling() const { return cancel_requested_ && !is_complete(); }

  // Overrides for `AppInstallProgress`.
  void OnCheckingForUpdate() override;
  void OnUpdateAvailable(const std::string& app_id,
                         const std::u16string& app_name,
                         const base::Version& version) override;
  void OnWaitingToDownload(const std::string& app_id,
                           const std::u16string& app_name) override;
  void OnDownloading(const std::string& app_id,
                     const std::u16string& app_name,
                     std::optional<base::TimeDelta> time_remaining,
                     int pos) override;
  void OnWaitingRetryDownload(const std::string& app_id,
                              const std::u16string& app_name,
                              base::Time next_retry_time) override;
  void OnWaitingToInstall(const std::string& app_id,
                          const std::u16string& app_name) override;
  void OnInstalling(const std::string& app_id,
                    const std::u16string& app_name,
                    std::optional<base::TimeDelta> time_remaining,
                    int pos) override;
  void OnPause() override;
  void OnComplete(const ObserverCompletionInfo& observer_info) override;

 private:
  struct ProgressState {
    int message_id = IDS_INITIALIZING_BASE;
    int progress_pos = 0;
    bool is_marquee = true;
    bool complete = false;
    std::string completion_text;
    std::u16string app_name;
  };

  // Replaces the state and runs `on_changed_`.
  void SetState(ProgressState state);

  const base::RepeatingClosure on_changed_;
  const LanguageInfo language_info_;
  std::u16string bundle_name_;
  ProgressState state_;
  bool cancel_requested_ = false;
};

}  // namespace updater::ui

#endif  // CHROME_UPDATER_WIN_UI_WEBVIEW2_PROGRESS_MODEL_H_
