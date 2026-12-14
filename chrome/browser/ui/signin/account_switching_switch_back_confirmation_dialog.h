// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SIGNIN_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_H_
#define CHROME_BROWSER_UI_SIGNIN_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_H_

#include <memory>
#include <optional>

#include "base/functional/callback_forward.h"
#include "components/sync_device_info/device_info.h"
#include "ui/base/interaction/element_identifier.h"

class BrowserWindowInterface;
class SigninModalDialog;
struct CoreAccountInfo;

namespace signin {
class IdentityManager;
}  // namespace signin

DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingSwitchBackConfirmationDialogPrimaryBodyElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingSwitchBackConfirmationDialogSecondaryBodyElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingSwitchBackConfirmationDialogConfirmButtonElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingSwitchBackConfirmationDialogCancelButtonElementId);

// Creates and shows the Smart Account Switching browser-modal confirmation
// dialog before switching the profile's primary account back from
// `current_account` to `target_account`. `remote_device_form_factor` is the
// form factor of the most recently updated other signed-in Chrome device for
// `current_account`, or `std::nullopt` if none is available, and selects the
// primary body copy. Auto-closes without invoking `on_confirm` if
// `current_account` stops being the valid primary account or `target_account`
// loses its valid refresh token in `identity_manager`. Invokes `on_confirm`
// only when the user accepts the dialog, and invokes `on_close` exactly once
// when the dialog closes. Implemented in
// chrome/browser/ui/views/profiles/account_switching_switch_back_confirmation_dialog_views.cc.
std::unique_ptr<SigninModalDialog>
CreateAccountSwitchingSwitchBackConfirmationDialog(
    BrowserWindowInterface& browser,
    signin::IdentityManager& identity_manager,
    const CoreAccountInfo& current_account,
    const CoreAccountInfo& target_account,
    std::optional<syncer::DeviceInfo::FormFactor> remote_device_form_factor,
    base::OnceClosure on_confirm,
    base::OnceClosure on_close);

#endif  // CHROME_BROWSER_UI_SIGNIN_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_H_
