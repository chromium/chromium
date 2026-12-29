// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/win/ui/webview2_progress_model.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/version.h"
#include "chrome/updater/app/app_install_progress.h"
#include "chrome/updater/util/util.h"
#include "chrome/updater/win/ui/l10n_util.h"
#include "chrome/updater/win/ui/resources/updater_installer_strings.h"
#include "chrome/updater/win/ui/ui_util.h"

namespace updater::ui {

WebView2ProgressModel::WebView2ProgressModel(base::RepeatingClosure on_changed)
    : on_changed_(std::move(on_changed)),
      language_info_(GetLanguageInfo(base::UTF8ToWide(GetTagLanguage()))) {}

WebView2ProgressModel::~WebView2ProgressModel() = default;

WebView2Presentation WebView2ProgressModel::GetPresentation() const {
  const std::wstring& translation = language_info_.translation;
  std::string canceling_text =
      base::WideToUTF8(GetLocalizedString(IDS_CANCELING_BASE, translation));
  std::string status_text;
  if (is_canceling()) {
    status_text = canceling_text;
  } else if (state_.complete && !state_.completion_text.empty()) {
    status_text = state_.completion_text;
  } else {
    status_text =
        base::WideToUTF8(GetLocalizedString(state_.message_id, translation));
  }
  // Use "\n" line breaks in every status, including success and error
  // summaries.
  base::ReplaceSubstringsAfterOffset(&status_text, 0, "\r\n", "\n");
  std::ranges::replace(status_text, '\r', '\n');
  return {
      .status_text = std::move(status_text),
      .title =
          base::WideToUTF8(GetInstallerDisplayName(bundle_name_, translation)),
      .language = language_info_.language,
      .is_rtl = language_info_.is_rtl,
      .cancel_text = base::WideToUTF8(
          GetLocalizedString(IDS_CANCEL_INSTALLATION_BASE, translation)),
      .canceling_text = std::move(canceling_text),
      .close_text = base::WideToUTF8(
          GetLocalizedString(IDS_UPDATER_CLOSE_BASE, translation)),
      .app_name = base::UTF16ToUTF8(state_.app_name),
      .progress = state_.progress_pos,
      .is_marquee = state_.is_marquee,
      .is_complete = state_.complete,
      .is_canceling = is_canceling(),
  };
}

void WebView2ProgressModel::SetCanceling() {
  if (cancel_requested_ || is_complete()) {
    return;
  }
  cancel_requested_ = true;
  on_changed_.Run();
}

void WebView2ProgressModel::SetState(ProgressState state) {
  state_ = std::move(state);
  on_changed_.Run();
}

void WebView2ProgressModel::OnCheckingForUpdate() {
  SetState({.message_id = IDS_WAITING_TO_CONNECT_BASE});
}

void WebView2ProgressModel::OnUpdateAvailable(const std::string& app_id,
                                              const std::u16string& app_name,
                                              const base::Version& version) {}

void WebView2ProgressModel::OnWaitingToDownload(
    const std::string& app_id,
    const std::u16string& app_name) {
  // Show the connection status. The native window leaves this label blank.
  SetState({.message_id = IDS_WAITING_TO_CONNECT_BASE, .app_name = app_name});
}

void WebView2ProgressModel::OnDownloading(
    const std::string& app_id,
    const std::u16string& app_name,
    const std::optional<base::TimeDelta> time_remaining,
    int pos) {
  SetState({.message_id = time_remaining && time_remaining->InSeconds() == 0
                              ? IDS_DOWNLOADING_COMPLETED_BASE
                              : IDS_DOWNLOADING_BASE,
            .progress_pos = pos,
            .is_marquee = pos <= 0,
            .app_name = app_name});
}

void WebView2ProgressModel::OnWaitingRetryDownload(
    const std::string& app_id,
    const std::u16string& app_name,
    base::Time next_retry_time) {}

void WebView2ProgressModel::OnWaitingToInstall(const std::string& app_id,
                                               const std::u16string& app_name) {
  SetState({.message_id = IDS_WAITING_TO_INSTALL_BASE, .app_name = app_name});
}

void WebView2ProgressModel::OnInstalling(
    const std::string& app_id,
    const std::u16string& app_name,
    const std::optional<base::TimeDelta> time_remaining,
    int pos) {
  SetState({.message_id = IDS_INSTALLING_BASE,
            .progress_pos = pos,
            .is_marquee = pos <= 0,
            .app_name = app_name});
}

void WebView2ProgressModel::OnPause() {}

void WebView2ProgressModel::OnComplete(
    const ObserverCompletionInfo& observer_info) {
  const bool success =
      IsCompletionCodeSuccess(GetBundleCompletionCode(observer_info));
  // Reuse the native UI's selection of detailed, already localized errors.
  const std::string message =
      success
          ? base::UTF16ToUTF8(observer_info.completion_text)
          : base::WideToUTF8(GetBundleCompletionErrorMessages(observer_info));
  SetState({.message_id = success ? IDS_BUNDLE_INSTALLED_SUCCESSFULLY_BASE
                                  : IDS_INSTALL_UPDATER_FAILED_BASE,
            .progress_pos = 100,
            .is_marquee = false,
            .complete = true,
            .completion_text = message});
}

}  // namespace updater::ui
