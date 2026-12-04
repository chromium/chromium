// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_ANALYSIS_DIALOG_DELEGATE_BASE_H_
#define CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_ANALYSIS_DIALOG_DELEGATE_BASE_H_

#include <cstddef>
#include <string>

#include "base/memory/raw_ptr.h"
#include "components/enterprise/connectors/core/common.h"
#include "content/public/browser/web_contents.h"

namespace enterprise_connectors {

class ContentAnalysisDelegateBase;

// Platform-agnostic representation of dialog shown to a user while content
// analysis is ongoing and after a verdict is reached. This class holds the
// dialog's state and computes the messages and buttons that should be shown,
// while subclasses implement the platform-specific UI.
class ContentAnalysisDialogDelegateBase {
 public:
  // Enum used to represent what the dialog is currently showing.
  enum class State {
    // The dialog is shown with an explanation that the scan is being performed
    // and that the result is pending.
    PENDING,

    // The dialog is shown with a short message indicating that the scan was a
    // success and that the user may proceed with their upload, drag-and-drop or
    // paste.
    SUCCESS,

    // The dialog is shown with a message indicating that the scan was a failure
    // and that the user may not proceed with their upload, drag-and-drop or
    // paste.
    FAILURE,

    // The dialog is shown with a message indicating that the scan was a
    // failure, but that the user may proceed with their upload, drag-and-drop
    // or paste if they want to.
    WARNING,

    // The dialog is shown with a message indicating that the user has the
    // option to force save the file to cloud storage.
    FORCE_SAVE_TO_CLOUD,
  };

  // Maximum number of characters accepted as a bypass justification.
  static constexpr size_t kMaxBypassJustificationLength = 280;

  ContentAnalysisDialogDelegateBase(const ContentAnalysisDialogDelegateBase&) =
      delete;
  ContentAnalysisDialogDelegateBase& operator=(
      const ContentAnalysisDialogDelegateBase&) = delete;
  virtual ~ContentAnalysisDialogDelegateBase();

  // Updates `final_result_` and `dialog_state_`.
  void UpdateStateFromFinalResult(FinalContentAnalysisResult final_result);

  // Resets internal members to avoid dangling pointers. Only call this when the
  // owning dialog is about to be destroyed.
  virtual void Shutdown();

  // Accessors to simplify `dialog_state_` checking.
  bool is_success() const { return dialog_state_ == State::SUCCESS; }
  bool is_failure() const { return dialog_state_ == State::FAILURE; }
  bool is_warning() const { return dialog_state_ == State::WARNING; }
  bool is_pending() const { return dialog_state_ == State::PENDING; }
  bool is_force_save_to_cloud() const {
    return dialog_state_ == State::FORCE_SAVE_TO_CLOUD;
  }

  bool has_learn_more_url() const;
  bool bypass_requires_justification() const;
  bool is_cloud() const;
  FinalContentAnalysisResult final_result() const;

 protected:
  ContentAnalysisDialogDelegateBase(
      ContentAnalysisDelegateBase* delegate,
      content::WebContents::Getter web_contents_getter,
      bool is_cloud,
      DeepScanAccessPoint access_point,
      int files_count,
      FinalContentAnalysisResult final_result);

  // Helper functions to get various parts of the dialog depending on the
  // values of `dialog_state_` and `delegate_base_`.
  std::u16string GetCancelButtonText() const;
  std::u16string GetDialogMessage() const;
  std::u16string GetPendingMessage() const;
  std::u16string GetFailureMessage() const;
  std::u16string GetWarningMessage() const;
  std::u16string GetSuccessMessage() const;
  std::u16string GetCustomMessage() const;
  std::u16string GetForceSaveToCloudMessage() const;

  bool is_print_scan() const;
  bool has_custom_message() const;
  bool has_custom_message_ranges() const;

  // Returns true if a bypass justification of `length` characters can be
  // submitted.
  static bool IsBypassJustificationLengthValid(size_t length);

  // Returns the label indicating how many characters out of the maximum have
  // been entered as a bypass justification.
  static std::u16string GetBypassJustificationLengthLabel(size_t length);

  // Opens the admin-provided "learn more" URL in a new tab.
  void OpenLearnMoreUrl();

  State dialog_state() const { return dialog_state_; }
  const ContentAnalysisDelegateBase* delegate_base() const {
    return delegate_base_;
  }
  const content::WebContents::Getter& web_contents_getter() const {
    return web_contents_getter_;
  }

 private:
  // Used to show the appropriate message.
  FinalContentAnalysisResult final_result_;

  // Used to show the appropriate dialog depending on the scan's status.
  State dialog_state_ = State::PENDING;

  // Should be owned by the parent of this class.
  raw_ptr<const ContentAnalysisDelegateBase> delegate_base_;

  content::WebContents::Getter web_contents_getter_;

  // True when performing a cloud-based content analysis, false when performing
  // a locally based content analysis.
  bool is_cloud_ = true;

  // The access point that caused this dialog to open. This changes what text
  // and top image are shown to the user.
  DeepScanAccessPoint access_point_;

  // Indicates whether the scan being done is for files (files_count_>0) or for
  // text (files_count_==0). This changes what text and top image are shown to
  // the user.
  int files_count_;
};

}  // namespace enterprise_connectors

#endif  // CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_ANALYSIS_DIALOG_DELEGATE_BASE_H_
