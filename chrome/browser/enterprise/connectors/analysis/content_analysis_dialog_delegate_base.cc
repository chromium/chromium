// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_delegate_base.h"

#include <string>
#include <utility>

#include "base/check.h"
#include "base/logging.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/grit/generated_resources.h"
#include "components/enterprise/connectors/core/content_analysis_delegate_base.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"

namespace enterprise_connectors {

ContentAnalysisDialogDelegateBase::~ContentAnalysisDialogDelegateBase() =
    default;

void ContentAnalysisDialogDelegateBase::UpdateStateFromFinalResult(
    FinalContentAnalysisResult final_result) {
  final_result_ = final_result;
  switch (final_result_) {
    case FinalContentAnalysisResult::ENCRYPTED_FILES:
    case FinalContentAnalysisResult::LARGE_FILES:
    case FinalContentAnalysisResult::FAIL_CLOSED:
    case FinalContentAnalysisResult::FAILURE:
    case FinalContentAnalysisResult::CANCELLED:
      dialog_state_ = State::FAILURE;
      break;
    // KEPT_IN_MANAGED_CHROME uses toasts and does not use dialogs.
    // No dialogue is shown to the user.
    case FinalContentAnalysisResult::KEPT_IN_MANAGED_CHROME:
    case FinalContentAnalysisResult::SUCCESS:
      dialog_state_ = State::SUCCESS;
      break;
    case FinalContentAnalysisResult::WARNING:
      dialog_state_ = State::WARNING;
      break;
    case FinalContentAnalysisResult::FORCE_SAVE_TO_CLOUD:
      dialog_state_ = State::FORCE_SAVE_TO_CLOUD;
      break;
  }
}

void ContentAnalysisDialogDelegateBase::Shutdown() {
  delegate_base_ = nullptr;
}

bool ContentAnalysisDialogDelegateBase::has_learn_more_url() const {
  return delegate_base_->GetCustomLearnMoreUrl().has_value();
}

bool ContentAnalysisDialogDelegateBase::bypass_requires_justification() const {
  return delegate_base_->BypassRequiresJustification();
}

bool ContentAnalysisDialogDelegateBase::is_cloud() const {
  return is_cloud_;
}

FinalContentAnalysisResult ContentAnalysisDialogDelegateBase::final_result()
    const {
  return final_result_;
}

ContentAnalysisDialogDelegateBase::ContentAnalysisDialogDelegateBase(
    ContentAnalysisDelegateBase* delegate,
    content::WebContents::Getter web_contents_getter,
    bool is_cloud,
    DeepScanAccessPoint access_point,
    int files_count,
    FinalContentAnalysisResult final_result)
    : final_result_(final_result),
      delegate_base_(delegate),
      web_contents_getter_(std::move(web_contents_getter)),
      is_cloud_(is_cloud),
      access_point_(access_point),
      files_count_(files_count) {}

std::u16string ContentAnalysisDialogDelegateBase::GetCancelButtonText() const {
  auto overriden_text = delegate_base_->OverrideCancelButtonText();
  if (overriden_text) {
    return overriden_text.value();
  }

  int text_id = 0;
  switch (dialog_state_) {
    case State::SUCCESS:
      NOTREACHED();
    case State::PENDING:
      text_id = IDS_DEEP_SCANNING_DIALOG_CANCEL_UPLOAD_BUTTON;
      break;
    case State::FORCE_SAVE_TO_CLOUD:
    case State::FAILURE:
      text_id = IDS_CLOSE;
      break;
    case State::WARNING:
      text_id = IDS_DEEP_SCANNING_DIALOG_CANCEL_WARNING_BUTTON;
      break;
  }
  return l10n_util::GetStringUTF16(text_id);
}

std::u16string ContentAnalysisDialogDelegateBase::GetDialogMessage() const {
  switch (dialog_state_) {
    case State::PENDING:
      return GetPendingMessage();
    case State::FORCE_SAVE_TO_CLOUD:
      return GetForceSaveToCloudMessage();
    case State::FAILURE:
      return GetFailureMessage();
    case State::SUCCESS:
      return GetSuccessMessage();
    case State::WARNING:
      return GetWarningMessage();
  }
}

std::u16string ContentAnalysisDialogDelegateBase::GetPendingMessage() const {
  CHECK(is_pending());
  if (is_print_scan()) {
    return l10n_util::GetStringUTF16(
        IDS_DEEP_SCANNING_DIALOG_PRINT_PENDING_MESSAGE);
  }

  return l10n_util::GetPluralStringFUTF16(
      IDS_DEEP_SCANNING_DIALOG_UPLOAD_PENDING_MESSAGE, files_count_);
}

std::u16string ContentAnalysisDialogDelegateBase::GetFailureMessage() const {
  CHECK(is_failure());

  // If the admin has specified a custom message for this failure, it takes
  // precedence over the generic ones.
  if (has_custom_message()) {
    return GetCustomMessage();
  }

  if (final_result_ == FinalContentAnalysisResult::FAIL_CLOSED) {
    DVLOG(1) << __func__ << ": display fail-closed message.";
    return l10n_util::GetStringUTF16(
        IDS_DEEP_SCANNING_DIALOG_UPLOAD_FAIL_CLOSED_MESSAGE);
  }

  if (final_result_ == FinalContentAnalysisResult::LARGE_FILES) {
    if (is_print_scan()) {
      return l10n_util::GetStringUTF16(
          IDS_DEEP_SCANNING_DIALOG_LARGE_PRINT_FAILURE_MESSAGE);
    }
    return l10n_util::GetPluralStringFUTF16(
        IDS_DEEP_SCANNING_DIALOG_LARGE_FILE_FAILURE_MESSAGE, files_count_);
  }

  if (final_result_ == FinalContentAnalysisResult::ENCRYPTED_FILES) {
    return l10n_util::GetPluralStringFUTF16(
        IDS_DEEP_SCANNING_DIALOG_ENCRYPTED_FILE_FAILURE_MESSAGE, files_count_);
  }

  if (is_print_scan()) {
    return l10n_util::GetStringUTF16(
        IDS_DEEP_SCANNING_DIALOG_PRINT_WARNING_MESSAGE);
  }

  return l10n_util::GetPluralStringFUTF16(
      IDS_DEEP_SCANNING_DIALOG_UPLOAD_FAILURE_MESSAGE, files_count_);
}

std::u16string ContentAnalysisDialogDelegateBase::GetWarningMessage() const {
  CHECK(is_warning());

  // If the admin has specified a custom message for this warning, it takes
  // precedence over the generic one.
  if (has_custom_message()) {
    return GetCustomMessage();
  }

  if (is_print_scan()) {
    return l10n_util::GetStringUTF16(
        IDS_DEEP_SCANNING_DIALOG_PRINT_WARNING_MESSAGE);
  }

  return l10n_util::GetPluralStringFUTF16(
      IDS_DEEP_SCANNING_DIALOG_UPLOAD_WARNING_MESSAGE, files_count_);
}

std::u16string ContentAnalysisDialogDelegateBase::GetSuccessMessage() const {
  CHECK(is_success());
  if (is_print_scan()) {
    return l10n_util::GetStringUTF16(
        IDS_DEEP_SCANNING_DIALOG_PRINT_SUCCESS_MESSAGE);
  }
  return l10n_util::GetPluralStringFUTF16(
      IDS_DEEP_SCANNING_DIALOG_SUCCESS_MESSAGE, files_count_);
}

std::u16string ContentAnalysisDialogDelegateBase::GetCustomMessage() const {
  CHECK(is_warning() || is_failure() || is_force_save_to_cloud());
  CHECK(has_custom_message());
  return *(delegate_base_->GetCustomMessage());
}

std::u16string ContentAnalysisDialogDelegateBase::GetForceSaveToCloudMessage()
    const {
  CHECK(is_force_save_to_cloud());

  if (has_custom_message()) {
    return GetCustomMessage();
  }

  std::u16string filename =
      delegate_base_->GetFilename().has_value()
          ? delegate_base_->GetFilename().value()
          : l10n_util::GetStringUTF16(
                IDS_DEEP_SCANNING_DIALOG_SAVE_TO_CLOUD_FILENAME_PLACEHOLDER);
  return l10n_util::GetStringFUTF16(
      IDS_DEEP_SCANNING_DIALOG_SAVE_TO_CLOUD_STORAGE_MESSAGE, filename);
}

bool ContentAnalysisDialogDelegateBase::is_print_scan() const {
  return access_point_ == DeepScanAccessPoint::PRINT;
}

bool ContentAnalysisDialogDelegateBase::has_custom_message() const {
  return delegate_base_->GetCustomMessage().has_value();
}

bool ContentAnalysisDialogDelegateBase::has_custom_message_ranges() const {
  return delegate_base_->GetCustomRuleMessageRanges().has_value();
}

// static
bool ContentAnalysisDialogDelegateBase::IsBypassJustificationLengthValid(
    size_t length) {
  return length > 0 && length <= kMaxBypassJustificationLength;
}

// static
std::u16string
ContentAnalysisDialogDelegateBase::GetBypassJustificationLengthLabel(
    size_t length) {
  return l10n_util::GetStringFUTF16(
      IDS_DEEP_SCANNING_DIALOG_BYPASS_JUSTIFICATION_TEXT_LIMIT_LABEL,
      base::NumberToString16(length),
      base::NumberToString16(kMaxBypassJustificationLength));
}

void ContentAnalysisDialogDelegateBase::OpenLearnMoreUrl() {
  CHECK(has_learn_more_url());
  content::WebContents* web_contents = web_contents_getter_.Run();
  if (!web_contents) {
    return;
  }
  web_contents->OpenURL(content::OpenURLParams::CreateBrowserInitiated(
                            (*delegate_base_->GetCustomLearnMoreUrl()),
                            ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                            ui::PAGE_TRANSITION_LINK),
                        /*navigation_handle_callback=*/{});
}

}  // namespace enterprise_connectors
