// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webid/dialog_transition.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/memory/scoped_refptr.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webid/dialog_state.h"
#include "content/public/browser/webid/dialog_controller.h"
#include "content/public/browser/webid/identity_request_account.h"
#include "content/public/common/content_features.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom-shared.h"
#include "url/gurl.h"

namespace webid {

namespace {

using AccountPtr = scoped_refptr<content::IdentityRequestAccount>;
using IdpPtr = scoped_refptr<content::IdentityProviderData>;
using DismissReason = content::webid::DialogController::DismissReason;
using LinkType = content::webid::DialogController::LinkType;

}  // namespace

namespace event {

AccountChosen::AccountChosen(AccountPtr account)
    : account(std::move(account)) {}
AccountChosen::AccountChosen(const AccountChosen&) = default;
AccountChosen::AccountChosen(AccountChosen&&) noexcept = default;
AccountChosen& AccountChosen::operator=(const AccountChosen&) = default;
AccountChosen& AccountChosen::operator=(AccountChosen&&) = default;
AccountChosen::~AccountChosen() = default;

AccountSelectedDirectly::AccountSelectedDirectly(AccountPtr account)
    : account(std::move(account)) {}
AccountSelectedDirectly::AccountSelectedDirectly(
    const AccountSelectedDirectly&) = default;
AccountSelectedDirectly::AccountSelectedDirectly(
    AccountSelectedDirectly&&) noexcept = default;
AccountSelectedDirectly& AccountSelectedDirectly::operator=(
    const AccountSelectedDirectly&) = default;
AccountSelectedDirectly& AccountSelectedDirectly::operator=(
    AccountSelectedDirectly&&) = default;
AccountSelectedDirectly::~AccountSelectedDirectly() = default;

LoadingStarted::LoadingStarted(std::string idp_for_display,
                               blink::mojom::RpContext rp_context)
    : idp_for_display(std::move(idp_for_display)), rp_context(rp_context) {}
LoadingStarted::LoadingStarted(const LoadingStarted&) = default;
LoadingStarted::LoadingStarted(LoadingStarted&&) noexcept = default;
LoadingStarted& LoadingStarted::operator=(const LoadingStarted&) = default;
LoadingStarted& LoadingStarted::operator=(LoadingStarted&&) = default;
LoadingStarted::~LoadingStarted() = default;

AutoReauthnStarted::AutoReauthnStarted(AccountPtr account)
    : account(std::move(account)) {}
AutoReauthnStarted::AutoReauthnStarted(const AutoReauthnStarted&) = default;
AutoReauthnStarted::AutoReauthnStarted(AutoReauthnStarted&&) noexcept = default;
AutoReauthnStarted& AutoReauthnStarted::operator=(const AutoReauthnStarted&) =
    default;
AutoReauthnStarted& AutoReauthnStarted::operator=(AutoReauthnStarted&&) =
    default;
AutoReauthnStarted::~AutoReauthnStarted() = default;

IdpLoginRequired::IdpLoginRequired(IdpPtr idp) : idp(std::move(idp)) {}
IdpLoginRequired::IdpLoginRequired(const IdpLoginRequired&) = default;
IdpLoginRequired::IdpLoginRequired(IdpLoginRequired&&) noexcept = default;
IdpLoginRequired& IdpLoginRequired::operator=(const IdpLoginRequired&) =
    default;
IdpLoginRequired& IdpLoginRequired::operator=(IdpLoginRequired&&) = default;
IdpLoginRequired::~IdpLoginRequired() = default;

ErrorReceived::ErrorReceived(
    IdpPtr idp,
    std::optional<content::IdentityCredentialTokenError> error)
    : idp(std::move(idp)), error(std::move(error)) {}
ErrorReceived::ErrorReceived(const ErrorReceived&) = default;
ErrorReceived::ErrorReceived(ErrorReceived&&) noexcept = default;
ErrorReceived& ErrorReceived::operator=(const ErrorReceived&) = default;
ErrorReceived& ErrorReceived::operator=(ErrorReceived&&) = default;
ErrorReceived::~ErrorReceived() = default;

IdpChosen::IdpChosen(IdpPtr idp) : idp(std::move(idp)) {}
IdpChosen::IdpChosen(const IdpChosen&) = default;
IdpChosen::IdpChosen(IdpChosen&&) noexcept = default;
IdpChosen& IdpChosen::operator=(const IdpChosen&) = default;
IdpChosen& IdpChosen::operator=(IdpChosen&&) = default;
IdpChosen::~IdpChosen() = default;

ErrorAcknowledged::ErrorAcknowledged(bool more_details)
    : more_details(more_details) {}

Dismissed::Dismissed(DismissReason reason) : reason(reason) {}

LinkClicked::LinkClicked(LinkType link_type, GURL url)
    : link_type(link_type), url(std::move(url)) {}
LinkClicked::LinkClicked(const LinkClicked&) = default;
LinkClicked::LinkClicked(LinkClicked&&) noexcept = default;
LinkClicked& LinkClicked::operator=(const LinkClicked&) = default;
LinkClicked& LinkClicked::operator=(LinkClicked&&) = default;
LinkClicked::~LinkClicked() = default;

}  // namespace event

namespace effect {

ShowScreen::ShowScreen(DialogScreen screen) : screen(std::move(screen)) {}
ShowScreen::ShowScreen(DialogScreen screen, SurfaceType surface)
    : screen(std::move(screen)), surface(surface) {}
ShowScreen::ShowScreen(const ShowScreen&) = default;
ShowScreen::ShowScreen(ShowScreen&&) noexcept = default;
ShowScreen& ShowScreen::operator=(const ShowScreen&) = default;
ShowScreen& ShowScreen::operator=(ShowScreen&&) = default;
ShowScreen::~ShowScreen() = default;

ReopenAccountsOn::ReopenAccountsOn(SurfaceType surface) : surface(surface) {}

SelectAccount::SelectAccount(AccountPtr account)
    : account(std::move(account)) {}
SelectAccount::SelectAccount(const SelectAccount&) = default;
SelectAccount::SelectAccount(SelectAccount&&) noexcept = default;
SelectAccount& SelectAccount::operator=(const SelectAccount&) = default;
SelectAccount& SelectAccount::operator=(SelectAccount&&) = default;
SelectAccount::~SelectAccount() = default;

LoginToIdP::LoginToIdP(IdpPtr idp, bool can_append_hints)
    : idp(std::move(idp)), can_append_hints(can_append_hints) {}
LoginToIdP::LoginToIdP(const LoginToIdP&) = default;
LoginToIdP::LoginToIdP(LoginToIdP&&) noexcept = default;
LoginToIdP& LoginToIdP::operator=(const LoginToIdP&) = default;
LoginToIdP& LoginToIdP::operator=(LoginToIdP&&) = default;
LoginToIdP::~LoginToIdP() = default;

AcknowledgeError::AcknowledgeError(bool more_details)
    : more_details(more_details) {}

OpenUrl::OpenUrl(LinkType link_type, GURL url)
    : link_type(link_type), url(std::move(url)) {}
OpenUrl::OpenUrl(const OpenUrl&) = default;
OpenUrl::OpenUrl(OpenUrl&&) noexcept = default;
OpenUrl& OpenUrl::operator=(const OpenUrl&) = default;
OpenUrl& OpenUrl::operator=(OpenUrl&&) = default;
OpenUrl::~OpenUrl() = default;

Dismiss::Dismiss(DismissReason reason) : reason(reason) {}

}  // namespace effect

namespace screen {

bool CanActiveSurfaceShowAccountChooser(size_t idp_count) {
  return idp_count == 1u ||
         (idp_count > 1u &&
          base::FeatureList::IsEnabled(
              features::kFedCmActiveModeMultipleIdentityProviders));
}

bool ShouldConfirmPassiveAccountOnActive(
    const DialogState& state,
    const content::IdentityRequestAccount& account) {
  return base::FeatureList::IsEnabled(features::kFedCmIdpLinks) &&
         !account.fields.empty() &&
         CanActiveSurfaceShowAccountChooser(state.idps.size());
}

}  // namespace screen

bool NeedsLoginControl(const content::IdentityProviderData& idp) {
  return idp.idp_metadata.has_filtered_out_account ||
         idp.has_login_status_mismatch;
}

bool ShouldShowIdpLinks(const content::IdentityRequestAccount& account) {
  CHECK(account.identity_provider);
  if (!base::FeatureList::IsEnabled(features::kFedCmIdpLinks) ||
      account.fields.empty()) {
    return false;
  }
  const content::IdentityProviderMetadata& idp_metadata =
      account.identity_provider->idp_metadata;
  return !idp_metadata.account_management_url.is_empty() ||
         !idp_metadata.privacy_policy_url.is_empty() ||
         !idp_metadata.terms_of_service_url.is_empty();
}

bool ShouldUsePermissionContainerUi() {
  return base::FeatureList::IsEnabled(
             features::kFedCmPermissionUiWithContainer) ||
         base::FeatureList::IsEnabled(features::kFedCmIdpLinks);
}

bool IsIdpClaimedElseBrowserSignIn(
    const content::IdentityRequestAccount& account) {
  using LoginState = content::IdentityRequestAccount::LoginState;
  return account.idp_claimed_login_state.value_or(
             account.browser_trusted_login_state) == LoginState::kSignIn;
}

std::vector<AccountPtr> NewAccountsOf(const std::vector<AccountPtr>& accounts) {
  std::vector<AccountPtr> result;
  std::ranges::copy_if(
      accounts, std::back_inserter(result), [](const AccountPtr& account) {
        return account->display_priority ==
               content::IdentityRequestAccount::DisplayPriority::kNew;
      });
  return result;
}

size_t CountAccountsOrMismatches(const DialogState& state) {
  return state.accounts.size() +
         std::ranges::count_if(
             state.idps,
             &content::IdentityProviderData::has_login_status_mismatch);
}

DialogEffects ReshowAccountSelectionOrDismiss(const DialogState& state) {
  if (!screen::IsAccountSelection(state.screen)) {
    return {effect::Dismiss(DismissReason::kOther)};
  }
  return {effect::ShowScreen(state.screen)};
}

}  // namespace webid
