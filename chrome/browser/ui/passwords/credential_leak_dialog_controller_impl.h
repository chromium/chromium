// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_PASSWORDS_CREDENTIAL_LEAK_DIALOG_CONTROLLER_IMPL_H_
#define CHROME_BROWSER_UI_PASSWORDS_CREDENTIAL_LEAK_DIALOG_CONTROLLER_IMPL_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/passwords/credential_leak_dialog_controller.h"
#include "components/password_manager/core/browser/leak_detection_dialog_utils.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"

class CredentialLeakPrompt;
class PasswordsLeakDialogDelegate;

// A UI controller responsible for the credential leak dialog.
class CredentialLeakDialogControllerImpl
    : public CredentialLeakDialogController {
 public:
  CredentialLeakDialogControllerImpl(
      PasswordsLeakDialogDelegate* delegate,
      password_manager::CredentialLeakType leak_type,
      std::unique_ptr<
          password_manager::metrics_util::LeakDialogMetricsRecorder>);

  CredentialLeakDialogControllerImpl(
      const CredentialLeakDialogControllerImpl&) = delete;
  CredentialLeakDialogControllerImpl& operator=(
      const CredentialLeakDialogControllerImpl&) = delete;

  ~CredentialLeakDialogControllerImpl() override;

  // Pop up the credential leak dialog. Returns false if the prompt could not be
  // shown (e.g. another tab-modal UI is already blocking the tab).
  bool ShowCredentialLeakPrompt(std::unique_ptr<CredentialLeakPrompt> dialog);

  // CredentialLeakDialogController:
  bool IsShowingAccountChooser() const override;
  void OnCancelDialog() override;
  void OnAcceptDialog() override;
  void OnCloseDialog() override;
  void ResetDialog() override;
  std::u16string GetAcceptButtonLabel() const override;
  std::u16string GetCancelButtonLabel() const override;
  std::u16string GetDescription() const override;
  std::u16string GetTitle() const override;
  bool ShouldCheckPasswords() const override;
  bool ShouldShowCancelButton() const override;

 private:
  raw_ptr<PasswordsLeakDialogDelegate> delegate_;
  std::unique_ptr<password_manager::LeakDialogTraits> leak_dialog_traits_;

  // Metrics recorder for leak dialog related UMA and UKM logging.
  std::unique_ptr<password_manager::metrics_util::LeakDialogMetricsRecorder>
      metrics_recorder_;

  // Set during `~CredentialLeakDialogControllerImpl()` to suppress re-entrant
  // `OnCloseDialog()` calls while tearing down `credential_leak_dialog_`.
  bool is_destroying_ = false;

  // Must be declared last so C++ reverse member destruction tears down the
  // prompt before `metrics_recorder_`, `leak_dialog_traits_`, and `delegate_`,
  // ensuring `CredentialLeakDialogView::controller_` never dangles.
  std::unique_ptr<CredentialLeakPrompt> credential_leak_dialog_;
};

#endif  // CHROME_BROWSER_UI_PASSWORDS_CREDENTIAL_LEAK_DIALOG_CONTROLLER_IMPL_H_
