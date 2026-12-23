// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/ui/payments/autofill_progress_dialog_controller_impl.h"

#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "build/buildflag.h"
#include "components/autofill/core/browser/metrics/autofill_metrics.h"
#include "components/autofill/core/browser/ui/payments/autofill_progress_dialog_controller.h"
#include "components/autofill/core/browser/ui/payments/autofill_progress_ui_type.h"
#include "components/strings/grit/components_strings.h"
#include "ui/base/l10n/l10n_util.h"

namespace autofill {

AutofillProgressDialogControllerImpl::AutofillProgressDialogControllerImpl(
    AutofillProgressUiType autofill_progress_dialog_type,
    base::OnceClosure cancel_callback)
    : autofill_progress_dialog_type_(autofill_progress_dialog_type),
      cancel_callback_(std::move(cancel_callback)) {}

AutofillProgressDialogControllerImpl::~AutofillProgressDialogControllerImpl() {
  // This if-statement is entered in the case where the tab is closed. When the
  // tab is closed, the controller is destroyed before the view is destroyed, so
  // we need to invalidate the pointer to `this` in
  // `autofill_progress_dialog_view_` and trigger `OnDismissed()` manually.
  if (autofill_progress_dialog_view_) {
    autofill_progress_dialog_view_->InvalidateControllerForCallbacks();
    OnDismissed(/*is_canceled_by_user=*/true);
    autofill_progress_dialog_view_ = nullptr;
  }
}

void AutofillProgressDialogControllerImpl::ShowDialog(
    CreateAndShowViewCallback create_and_show_view_callback) {
  if (autofill_progress_dialog_view_) {
    return;
  }

  base::WeakPtr<AutofillProgressDialogControllerImpl> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  auto view = std::move(create_and_show_view_callback).Run();
  // Creating and showing the view may synchronously close an existing modal
  // dialog, which can close the tab and destroy `this`.
  if (!weak_this) {
    return;
  }

  autofill_progress_dialog_view_ = std::move(view);

  if (autofill_progress_dialog_view_) {
    AutofillMetrics::LogProgressDialogShown(autofill_progress_dialog_type_);
  }
}

void AutofillProgressDialogControllerImpl::DismissDialog(
    bool show_confirmation_before_closing,
    base::OnceClosure no_interactive_authentication_callback) {
  if (!autofill_progress_dialog_view_) {
    return;
  }

  no_interactive_authentication_callback_ =
      std::move(no_interactive_authentication_callback);

  autofill_progress_dialog_view_->Dismiss(show_confirmation_before_closing,
                                          /*is_canceled_by_user=*/false);
}

void AutofillProgressDialogControllerImpl::OnDismissed(
    bool is_canceled_by_user) {
  // Log before destroying the view or running callbacks, since either may
  // synchronously destroy `this`.
  AutofillMetrics::LogProgressDialogResultMetric(
      is_canceled_by_user, autofill_progress_dialog_type_);

  // Move callbacks to locals and clear the view before invoking callbacks, as
  // destroying the view or running a callback may synchronously destroy `this`.
  base::OnceClosure cancel_callback = std::move(cancel_callback_);
  base::OnceClosure no_interactive_authentication_callback =
      std::move(no_interactive_authentication_callback_);
  autofill_progress_dialog_view_.reset();

  if (is_canceled_by_user) {
    if (cancel_callback) {
      std::move(cancel_callback).Run();
    }
  } else if (no_interactive_authentication_callback) {
    std::move(no_interactive_authentication_callback).Run();
  }
}

std::u16string AutofillProgressDialogControllerImpl::GetLoadingTitle() const {
  switch (autofill_progress_dialog_type_) {
    case AutofillProgressUiType::kVirtualCardUnmaskProgressUi:
    case AutofillProgressUiType::kServerCardUnmaskProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_CARD_UNMASK_PROGRESS_DIALOG_TITLE);
    case AutofillProgressUiType::kServerIbanUnmaskProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_IBAN_UNMASK_PROGRESS_DIALOG_TITLE);
    case AutofillProgressUiType::k3dsFetchVcnProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_LOADING_AND_CONSENT_DIALOG_TITLE_VCN_3DS);
    case AutofillProgressUiType::kCardInfoRetrievalEnrolledUnmaskProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_CARD_INFO_RETRIEVAL_ENROLLED_CARD_UNMASK_PROGRESS_DIALOG_TITLE);
    case AutofillProgressUiType::kBnplFetchVcnProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_BNPL_FETCH_VCN_PROGRESS_DIALOG_TITLE);
    case AutofillProgressUiType::kBnplAmountExtractionProgressUi:
    // String is not needed here because the Android (Clank) flow sets it on
    // the Java side and on the desktop side, the select issuer dialog is used
    // for the progress screen in this scenario.
    case AutofillProgressUiType::kUnspecified:
      NOTREACHED();
  }
}

std::u16string AutofillProgressDialogControllerImpl::GetConfirmationTitle()
    const {
  switch (autofill_progress_dialog_type_) {
    case AutofillProgressUiType::kVirtualCardUnmaskProgressUi:
    case AutofillProgressUiType::kServerCardUnmaskProgressUi:
    case AutofillProgressUiType::kCardInfoRetrievalEnrolledUnmaskProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_CARD_UNMASK_CONFIRMATION_DIALOG_TITLE);
    case AutofillProgressUiType::k3dsFetchVcnProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_LOADING_AND_CONSENT_DIALOG_TITLE_VCN_3DS);
    case AutofillProgressUiType::kBnplFetchVcnProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_BNPL_FETCH_VCN_PROGRESS_DIALOG_TITLE);
    case AutofillProgressUiType::kServerIbanUnmaskProgressUi:
    case AutofillProgressUiType::kBnplAmountExtractionProgressUi:
    // String is not needed here because the Android (Clank) flow sets it on
    // the Java side and on the desktop side, the select issuer dialog is used
    // for the progress screen in this scenario.
    case AutofillProgressUiType::kUnspecified:
      NOTREACHED();
  }
}

std::u16string AutofillProgressDialogControllerImpl::GetCancelButtonLabel()
    const {
  switch (autofill_progress_dialog_type_) {
    case AutofillProgressUiType::kVirtualCardUnmaskProgressUi:
    case AutofillProgressUiType::kServerCardUnmaskProgressUi:
    // TODO(crbug.com/296651406): Rename
    // IDS_AUTOFILL_CARD_UNMASK_CANCEL_BUTTON_LABEL to
    // IDS_AUTOFILL_PAYMENT_METHOD_UNMASK_CANCEL_BUTTON_LABEL
    case AutofillProgressUiType::kServerIbanUnmaskProgressUi:
    case AutofillProgressUiType::k3dsFetchVcnProgressUi:
    case AutofillProgressUiType::kBnplFetchVcnProgressUi:
    case AutofillProgressUiType::kCardInfoRetrievalEnrolledUnmaskProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_CARD_UNMASK_CANCEL_BUTTON_LABEL);
    case AutofillProgressUiType::kBnplAmountExtractionProgressUi:
    // String is not needed here because the Android (Clank) flow sets it on
    // the Java side and on the desktop side, the select issuer dialog is used
    // for the progress screen in this scenario.
    case AutofillProgressUiType::kUnspecified:
      NOTREACHED();
  }
}

std::u16string AutofillProgressDialogControllerImpl::GetLoadingMessage() const {
  switch (autofill_progress_dialog_type_) {
    case AutofillProgressUiType::kVirtualCardUnmaskProgressUi:
    case AutofillProgressUiType::kCardInfoRetrievalEnrolledUnmaskProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_CARD_UNMASK_PROGRESS_BAR_MESSAGE);
    case AutofillProgressUiType::kServerCardUnmaskProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_MASKED_SERVER_CARD_RISK_BASED_UNMASK_PROGRESS_BAR_MESSAGE);
    case AutofillProgressUiType::kServerIbanUnmaskProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_IBAN_UNMASK_PROGRESS_BAR_MESSAGE);
    case AutofillProgressUiType::k3dsFetchVcnProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_3DS_FETCH_VCN_PROGRESS_DIALOG_LOADING_MESSAGE);
    case AutofillProgressUiType::kBnplFetchVcnProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_BNPL_PROGRESS_DIALOG_LOADING_MESSAGE);
    case AutofillProgressUiType::kBnplAmountExtractionProgressUi:
    // String is not needed here because the Android (Clank) flow sets it on
    // the Java side and on the desktop side, the select issuer dialog is used
    // for the progress screen in this scenario.
    case AutofillProgressUiType::kUnspecified:
      NOTREACHED();
  }
}

std::u16string AutofillProgressDialogControllerImpl::GetConfirmationMessage()
    const {
  switch (autofill_progress_dialog_type_) {
    case AutofillProgressUiType::kVirtualCardUnmaskProgressUi:
    case AutofillProgressUiType::kServerCardUnmaskProgressUi:
    case AutofillProgressUiType::kCardInfoRetrievalEnrolledUnmaskProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_CARD_UNMASK_CONFIRMATION_MESSAGE);
    case AutofillProgressUiType::k3dsFetchVcnProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_3DS_FETCH_VCN_PROGRESS_DIALOG_CONFIRMATION_MESSAGE);
    case AutofillProgressUiType::kBnplFetchVcnProgressUi:
      return l10n_util::GetStringUTF16(
          IDS_AUTOFILL_BNPL_FETCH_VCN_PROGRESS_DIALOG_CONFIRMATION_MESSAGE);
    case AutofillProgressUiType::kServerIbanUnmaskProgressUi:
    case AutofillProgressUiType::kBnplAmountExtractionProgressUi:
    // String is not needed here because the Android (Clank) flow sets it on
    // the Java side and on the desktop side, the select issuer dialog is used
    // for the progress screen in this scenario.
    case AutofillProgressUiType::kUnspecified:
      NOTREACHED();
  }
}

base::WeakPtr<AutofillProgressDialogController>
AutofillProgressDialogControllerImpl::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

#if BUILDFLAG(IS_IOS)
base::WeakPtr<AutofillProgressDialogControllerImpl>
AutofillProgressDialogControllerImpl::GetImplWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}
#endif

}  // namespace autofill
