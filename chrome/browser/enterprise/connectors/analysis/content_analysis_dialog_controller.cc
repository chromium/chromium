// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_controller.h"

#include <cstddef>
#include <memory>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/safe_browsing/cloud_content_scanning/deep_scanning_utils.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/web_contents.h"

#include "base/win/windows_h_disallowed.h"

namespace enterprise_connectors {

namespace {

// These time values are non-const in order to be overridden in test so they
// complete faster.

// The number of dialogs shown from browser start that use prolonged latency.
size_t prolonged_latency_dialog_count = 1;
size_t dialog_shown_count = 0;

// These latencies will be used for the initial dialogs.
base::TimeDelta success_dialog_timeout_ = base::Seconds(2);

// Shortened latencies to be used for subsequent dialogs.
base::TimeDelta short_success_dialog_timeout_ = base::Seconds(0);

base::TimeDelta show_dialog_delay_ = base::Seconds(1);

ContentAnalysisDialogController::TestObserver* observer_for_testing = nullptr;

}  // namespace

// static
base::TimeDelta ContentAnalysisDialogController::GetSuccessDialogTimeout() {
  if (dialog_shown_count <= prolonged_latency_dialog_count) {
    return success_dialog_timeout_;
  }
  return short_success_dialog_timeout_;
}

// static
base::TimeDelta ContentAnalysisDialogController::ShowDialogDelay() {
  return show_dialog_delay_;
}

// static
ContentAnalysisDialogController*
ContentAnalysisDialogController::ShowForCopyJustification(
    content::WebContents* web_contents,
    std::unique_ptr<ContentAnalysisDelegateBase> delegate) {
  CHECK(web_contents, base::NotFatalUntil::M161);
  CHECK(delegate, base::NotFatalUntil::M161);
  return new ContentAnalysisDialogController(
      std::move(delegate), /*is_cloud=*/true, web_contents,
      DeepScanAccessPoint::COPY, /*files_count=*/0,
      FinalContentAnalysisResult::WARNING);
}

ContentAnalysisDialogController::ContentAnalysisDialogController(
    std::unique_ptr<ContentAnalysisDelegateBase> delegate,
    bool is_cloud,
    content::WebContents* contents,
    DeepScanAccessPoint access_point,
    int files_count,
    FinalContentAnalysisResult final_result,
    download::DownloadItem* download_item,
    bool allow_input_until_dialog_shown)
    : content::WebContentsObserver(contents),
      delegate_base_(std::move(delegate)),
      download_item_(download_item) {
  DVLOG(1) << __func__;
  CHECK(delegate_base_, base::NotFatalUntil::M161);

  dialog_delegate_ = ContentAnalysisDialogDelegateBase::Create(
      delegate_base_.get(), CreateWebContentsGetter(), is_cloud, access_point,
      files_count, final_result);

  if (observer_for_testing) {
    observer_for_testing->ConstructorCalled(dialog_delegate_.get(),
                                            base::TimeTicks::Now());
  }

  if (final_result != FinalContentAnalysisResult::SUCCESS) {
    dialog_delegate_->UpdateStateFromFinalResult(final_result);
  }

  if (download_item_) {
    download_item_->AddObserver(this);
  }

  // Because the display of the dialog is delayed, it won't block UI
  // interaction with the top level web contents until it is visible.  To block
  // interaction as of now, ignore input events manually, unless the caller
  // asked for input to be allowed until the dialog is shown.
  top_level_contents_ = GetTopLevelWebContents(web_contents())->GetWeakPtr();

  if (!allow_input_until_dialog_shown) {
    IgnoreInputEvents();
  }

  if (ShowDialogDelay().is_zero() || !dialog_delegate_->is_pending()) {
    DVLOG(1) << __func__ << ": Showing in ctor";
    ShowDialogNow();
  } else {
    content::GetUIThreadTaskRunner({})->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&ContentAnalysisDialogController::ShowDialogNow,
                       weak_ptr_factory_.GetWeakPtr()),
        ShowDialogDelay());
  }
}

void ContentAnalysisDialogController::ShowDialogNow() {
  if (will_be_deleted_soon_) {
    DVLOG(1) << __func__ << ": aborting since dialog will be deleted soon";
    return;
  }

  if (!dialog_delegate_->CanShowDialog()) {
    // No dialog can be shown on top of `web_contents()` (ex: it doesn't
    // correspond to a browser tab, like an extension background page reading
    // the clipboard). In such a case, we don't show a dialog and instead simply
    // accept/cancel the result immediately. See crbug.com/374120523 and
    // crbug.com/388049470 for more context.
    if (!dialog_delegate_->is_pending()) {
      content::GetUIThreadTaskRunner({})->PostTask(
          FROM_HERE,
          base::BindOnce(&ContentAnalysisDialogController::CancelButtonClicked,
                         weak_ptr_factory_.GetWeakPtr()));
    }
    return;
  }

  // If the web contents is still valid when the delay timer goes off and the
  // dialog has not yet been shown, show it now.
  if (web_contents() && !dialog_delegate_->IsDialogShowing()) {
    DVLOG(1) << __func__ << ": first time";
    // Store focus before `ShowDialog()` activates the dialog, and ensure input
    // is ignored regardless of the platform delegate implementation (a no-op
    // unless `allow_input_until_dialog_shown` skipped it in the ctor).
    IgnoreInputEvents();
    dialog_shown_count++;
    first_shown_timestamp_ = base::TimeTicks::Now();
    dialog_delegate_->ShowDialog(
        base::BindOnce(&ContentAnalysisDialogController::OnDialogClosed,
                       weak_ptr_factory_.GetWeakPtr()));
    if (observer_for_testing) {
      observer_for_testing->ViewsFirstShown(dialog_delegate_.get(),
                                            first_shown_timestamp_);
    }
  }
}

void ContentAnalysisDialogController::IgnoreInputEvents() {
  if (scoped_ignore_input_events_ || !top_level_contents_) {
    return;
  }
  top_level_contents_->StoreFocus();
  scoped_ignore_input_events_ =
      top_level_contents_->IgnoreInputEvents(std::nullopt);
}

void ContentAnalysisDialogController::AcceptButtonClicked() {
  accepted_or_cancelled_ = true;
  if (delegate_base_) {
    delegate_base_->BypassWarnings(dialog_delegate_->GetJustification());
  }
}

void ContentAnalysisDialogController::CancelButtonClicked() {
  accepted_or_cancelled_ = true;
  if (delegate_base_) {
    delegate_base_->Cancel(dialog_delegate_->is_warning());
  }
}

void ContentAnalysisDialogController::WebContentsDestroyed() {
  // If WebContents are destroyed, then the scan results don't matter so the
  // delegate can be destroyed as well.
  CancelDialogWithoutCallback();
}

void ContentAnalysisDialogController::PrimaryPageChanged(content::Page& page) {
  // If the primary page is changed, the scan results would be stale. So the
  // delegate should be reset and dialog should be cancelled.
  CancelDialogWithoutCallback();
}

void ContentAnalysisDialogController::ShowResult(
    FinalContentAnalysisResult result) {
  CHECK(dialog_delegate_->is_pending(), base::NotFatalUntil::M161);

  dialog_delegate_->UpdateStateFromFinalResult(result);

  UpdateDialog();
}

ContentAnalysisDialogController::~ContentAnalysisDialogController() {
  DVLOG(1) << __func__;

  if (top_level_contents_ && scoped_ignore_input_events_) {
    scoped_ignore_input_events_.reset();
    top_level_contents_->RestoreFocus();
  }
  if (download_item_) {
    download_item_->RemoveObserver(this);
  }
  if (observer_for_testing) {
    observer_for_testing->DestructorCalled(dialog_delegate_.get());
  }
}

bool ContentAnalysisDialogController::ShouldShowDialogNow() {
  CHECK(!dialog_delegate_->is_pending(), base::NotFatalUntil::M161);
  // If the final result is fail closed, display ui regardless of cloud or local
  // analysis.
  if (dialog_delegate_->final_result() ==
      FinalContentAnalysisResult::FAIL_CLOSED) {
    DVLOG(1) << __func__ << ": show fail-closed ui.";
    return true;
  }
  // Otherwise, show dialog now only if it is cloud analysis and the verdict is
  // not success.
  return dialog_delegate_->is_cloud() && !dialog_delegate_->is_success();
}

void ContentAnalysisDialogController::UpdateDialog() {
  if (!dialog_delegate_->IsDialogShowing() && !dialog_delegate_->is_pending()) {
    // If the dialog is no longer pending, a final verdict was received before
    // the dialog was displayed.  Show the verdict right away only if
    // ShouldShowDialogNow() returns true.
    ShouldShowDialogNow() ? ShowDialogNow() : CancelDialogAndDelete();
    return;
  }

  dialog_delegate_->UpdateDialogAppearance();

  // Schedule the dialog to close itself in the success case.
  if (dialog_delegate_->is_success()) {
    if (GetSuccessDialogTimeout() == base::Seconds(0)) {
      content::GetUIThreadTaskRunner({})->PostTask(
          FROM_HERE,
          base::BindOnce(
              &ContentAnalysisDialogController::OnDialogClosed,
              weak_ptr_factory_.GetWeakPtr(),
              ContentAnalysisDialogDelegateBase::CloseReason::kCancelled));
    } else {
      content::GetUIThreadTaskRunner({})->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(
              &ContentAnalysisDialogController::OnDialogClosed,
              weak_ptr_factory_.GetWeakPtr(),
              ContentAnalysisDialogDelegateBase::CloseReason::kCancelled),
          GetSuccessDialogTimeout());
    }
  }

  if (observer_for_testing) {
    observer_for_testing->DialogUpdated(dialog_delegate_.get(),
                                        dialog_delegate_->final_result());
  }

  // Cancel the dialog as it is updated in tests in the failure dialog case.
  // This is necessary to terminate tests that end when the dialog is closed.
  if (observer_for_testing && dialog_delegate_->is_failure()) {
    OnDialogClosed(ContentAnalysisDialogDelegateBase::CloseReason::kCancelled);
  }
}

void ContentAnalysisDialogController::CancelDialogAndDelete() {
  if (observer_for_testing) {
    observer_for_testing->CancelDialogAndDeleteCalled(
        dialog_delegate_.get(), dialog_delegate_->final_result());
  }

  if (dialog_delegate_->IsDialogShowing()) {
    DVLOG(1) << __func__ << ": dialog will be canceled";
    OnDialogClosed(ContentAnalysisDialogDelegateBase::CloseReason::kCancelled);
  } else {
    DVLOG(1) << __func__ << ": dialog will be deleted soon";
    will_be_deleted_soon_ = true;
    content::GetUIThreadTaskRunner({})->DeleteSoon(FROM_HERE, this);
  }
}

void ContentAnalysisDialogController::OnDialogClosed(
    ContentAnalysisDialogDelegateBase::CloseReason reason) {
  if (reason == ContentAnalysisDialogDelegateBase::CloseReason::kAccepted) {
    AcceptButtonClicked();
  }
  if (reason == ContentAnalysisDialogDelegateBase::CloseReason::kCancelled) {
    CancelButtonClicked();
  }

  dialog_delegate_->Shutdown();

  delete this;
}

ContentAnalysisDialogDelegateBase*
ContentAnalysisDialogController::dialog_delegate_for_testing() {
  return dialog_delegate_.get();
}

// static
void ContentAnalysisDialogController::SetSuccessDialogTimeoutForTesting(
    base::TimeDelta delta) {
  success_dialog_timeout_ = delta;
}

// static
void ContentAnalysisDialogController::SetShowDialogDelayForTesting(
    base::TimeDelta delta) {
  show_dialog_delay_ = delta;
}

// static
void ContentAnalysisDialogController::SetDialogShownCountForTesting(
    size_t count) {
  dialog_shown_count = count;
}

// static
void ContentAnalysisDialogController::SetObserverForTesting(
    TestObserver* observer) {
  observer_for_testing = observer;
}

void ContentAnalysisDialogController::OnDownloadUpdated(
    download::DownloadItem* download) {
  if (download->GetDangerType() ==
          download::DOWNLOAD_DANGER_TYPE_USER_VALIDATED &&
      !accepted_or_cancelled_) {
    // The user validated the verdict in another instance of
    // `ContentAnalysisDialogController`, so this one is now pointless and can
    // go away.
    CancelDialogWithoutCallback();
  }
}

void ContentAnalysisDialogController::OnDownloadOpened(
    download::DownloadItem* download) {
  if (!accepted_or_cancelled_) {
    CancelDialogWithoutCallback();
  }
}

void ContentAnalysisDialogController::OnDownloadDestroyed(
    download::DownloadItem* download) {
  // `CancelDialogWithoutCallback` will delete `this` so we need to preemptively
  // stop observing `download_item_`.
  download_item_->RemoveObserver(this);
  download_item_ = nullptr;

  if (!accepted_or_cancelled_) {
    CancelDialogWithoutCallback();
  }
}

void ContentAnalysisDialogController::CancelDialogWithoutCallback() {
  dialog_delegate_->Shutdown();

  // Reset `delegate` so no logic runs when the dialog is cancelled.
  delegate_base_.reset(nullptr);

  // The dialog may not be showing yet if it was delayed and never shown before
  // the verdict is known. In that case nothing else will delete `this`, so do
  // it here unless a deletion is already scheduled.
  if (dialog_delegate_->IsDialogShowing()) {
    OnDialogClosed(ContentAnalysisDialogDelegateBase::CloseReason::kCancelled);
  } else if (!will_be_deleted_soon_) {
    will_be_deleted_soon_ = true;
    content::GetUIThreadTaskRunner({})->DeleteSoon(FROM_HERE, this);
  }
}

content::WebContents::Getter
ContentAnalysisDialogController::CreateWebContentsGetter() {
  return base::BindRepeating(&ContentAnalysisDialogController::web_contents,
                             base::Unretained(this));
}

}  // namespace enterprise_connectors
