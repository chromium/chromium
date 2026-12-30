// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webid/dialog_state.h"

#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "content/public/browser/webid/dialog_controller.h"
#include "content/public/browser/webid/identity_request_account.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom-shared.h"

namespace webid {

namespace {

using AccountPtr = scoped_refptr<content::IdentityRequestAccount>;
using IdpPtr = scoped_refptr<content::IdentityProviderData>;

}  // namespace

namespace screen {

Loading::Loading(std::string idp_for_display,
                 blink::mojom::RpContext rp_context)
    : idp_for_display(std::move(idp_for_display)), rp_context(rp_context) {}
Loading::Loading(const Loading&) = default;
Loading::Loading(Loading&&) noexcept = default;
Loading& Loading::operator=(const Loading&) = default;
Loading& Loading::operator=(Loading&&) = default;
Loading::~Loading() = default;

AccountChooser::AccountChooser(std::vector<AccountPtr> accounts)
    : accounts(std::move(accounts)) {}
AccountChooser::AccountChooser(const AccountChooser&) = default;
AccountChooser::AccountChooser(AccountChooser&&) noexcept = default;
AccountChooser& AccountChooser::operator=(const AccountChooser&) = default;
AccountChooser& AccountChooser::operator=(AccountChooser&&) = default;
AccountChooser::~AccountChooser() = default;

AccountConfirmation::AccountConfirmation(AccountPtr account)
    : account(std::move(account)) {}
AccountConfirmation::AccountConfirmation(const AccountConfirmation&) = default;
AccountConfirmation::AccountConfirmation(AccountConfirmation&&) noexcept =
    default;
AccountConfirmation& AccountConfirmation::operator=(
    const AccountConfirmation&) = default;
AccountConfirmation& AccountConfirmation::operator=(AccountConfirmation&&) =
    default;
AccountConfirmation::~AccountConfirmation() = default;

IdpPicker::IdpPicker(bool can_go_back) : can_go_back(can_go_back) {}

Verifying::Verifying(AccountPtr account, SelectedBy selected_by)
    : account(std::move(account)), selected_by(selected_by) {}
Verifying::Verifying(const Verifying&) = default;
Verifying::Verifying(Verifying&&) noexcept = default;
Verifying& Verifying::operator=(const Verifying&) = default;
Verifying& Verifying::operator=(Verifying&&) = default;
Verifying::~Verifying() = default;

AutoReauthn::AutoReauthn(AccountPtr account) : account(std::move(account)) {}
AutoReauthn::AutoReauthn(const AutoReauthn&) = default;
AutoReauthn::AutoReauthn(AutoReauthn&&) noexcept = default;
AutoReauthn& AutoReauthn::operator=(const AutoReauthn&) = default;
AutoReauthn& AutoReauthn::operator=(AutoReauthn&&) = default;
AutoReauthn::~AutoReauthn() = default;

IdpLoginPrompt::IdpLoginPrompt(IdpPtr idp) : idp(std::move(idp)) {}
IdpLoginPrompt::IdpLoginPrompt(const IdpLoginPrompt&) = default;
IdpLoginPrompt::IdpLoginPrompt(IdpLoginPrompt&&) noexcept = default;
IdpLoginPrompt& IdpLoginPrompt::operator=(const IdpLoginPrompt&) = default;
IdpLoginPrompt& IdpLoginPrompt::operator=(IdpLoginPrompt&&) = default;
IdpLoginPrompt::~IdpLoginPrompt() = default;

Error::Error(IdpPtr idp,
             std::optional<content::IdentityCredentialTokenError> error)
    : idp(std::move(idp)), error(std::move(error)) {}
Error::Error(const Error&) = default;
Error::Error(Error&&) noexcept = default;
Error& Error::operator=(const Error&) = default;
Error& Error::operator=(Error&&) = default;
Error::~Error() = default;

bool IsAccountSelection(const DialogScreen& screen) {
  return std::holds_alternative<AccountChooser>(screen) ||
         std::holds_alternative<AccountConfirmation>(screen) ||
         std::holds_alternative<IdpPicker>(screen);
}

bool IsSignInProgress(const DialogScreen& screen) {
  return std::holds_alternative<Verifying>(screen) ||
         std::holds_alternative<AutoReauthn>(screen);
}

bool IsIdpSigninScreen(const DialogScreen& screen) {
  return std::holds_alternative<Loading>(screen) ||
         std::holds_alternative<IdpLoginPrompt>(screen) ||
         std::holds_alternative<AccountChooser>(screen) ||
         std::holds_alternative<IdpPicker>(screen);
}

}  // namespace screen

DialogState::DialogState()
    : rp_data(/*rp_for_display=*/std::u16string(),
              /*iframe_for_display=*/std::u16string()) {}
DialogState::DialogState(const DialogState&) = default;
DialogState::DialogState(DialogState&&) noexcept = default;
DialogState& DialogState::operator=(const DialogState&) = default;
DialogState& DialogState::operator=(DialogState&&) = default;
DialogState::~DialogState() = default;

}  // namespace webid
