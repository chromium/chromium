// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webid/dialog_state.h"

#include <array>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "content/public/browser/webid/dialog_controller.h"
#include "content/public/browser/webid/identity_request_account.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"

namespace webid {
namespace {

scoped_refptr<content::IdentityProviderData> MakeIdp(
    const std::string& display = "idp.example") {
  content::IdentityProviderMetadata metadata;
  metadata.config_url = GURL("https://" + display + "/fedcm.json");
  return base::MakeRefCounted<content::IdentityProviderData>(
      display, metadata,
      content::ClientMetadata(GURL(), GURL(), GURL(), gfx::Image()),
      blink::mojom::RpContext::kSignIn, /*format=*/std::nullopt,
      std::vector<content::IdentityRequestDialogDisclosureField>(),
      /*has_login_status_mismatch=*/false);
}

scoped_refptr<content::IdentityRequestAccount> MakeAccount(
    const std::string& id = "acct1") {
  return base::MakeRefCounted<content::IdentityRequestAccount>(
      id, id + "@idp.example", "User", id + "@idp.example", "User", "User",
      GURL(), /*phone=*/"", /*username=*/"",
      /*potentially_approved_site_hashes=*/std::vector<std::string>(),
      /*login_hints=*/std::vector<std::string>(),
      /*domain_hints=*/std::vector<std::string>(),
      /*labels=*/std::vector<std::string>());
}

content::webid::IdpPopup MakePopup() {
  return content::webid::IdpPopup(content::webid::IdpPopup::Type::kIdpLogin,
                                  GURL("https://idp.example/fedcm.json"),
                                  GURL("https://idp.example/login"));
}

// One screen of each kind, for tests that depend only on the kind of screen.
screen::Loading AnyLoading() {
  return screen::Loading("idp.example", blink::mojom::RpContext::kSignIn);
}

screen::AccountChooser AnyAccountChooser() {
  return screen::AccountChooser({MakeAccount()});
}

screen::AccountConfirmation AnyAccountConfirmation() {
  return screen::AccountConfirmation(MakeAccount());
}

screen::IdpPicker AnyIdpPicker() {
  return screen::IdpPicker(/*can_go_back=*/false);
}

screen::Verifying AnyVerifying() {
  return screen::Verifying(MakeAccount(),
                           screen::Verifying::SelectedBy::kUserOnScreen);
}

screen::AutoReauthn AnyAutoReauthn() {
  return screen::AutoReauthn(MakeAccount());
}

screen::IdpLoginPrompt AnyIdpLoginPrompt() {
  return screen::IdpLoginPrompt(MakeIdp());
}

screen::Error AnyError() {
  return screen::Error(MakeIdp(), /*error=*/std::nullopt);
}

TEST(DialogStateTest, DefaultStateInitializesToEmptyPassive) {
  DialogState state;
  EXPECT_EQ(state.rp_mode, blink::mojom::RpMode::kPassive);
  EXPECT_TRUE(state.rp_data.rp_for_display.empty());
  EXPECT_TRUE(state.rp_data.iframe_for_display.empty());
  EXPECT_TRUE(state.rp_data.rp_icon.IsEmpty());
  EXPECT_TRUE(state.idps.empty());
  EXPECT_TRUE(state.accounts.empty());
  EXPECT_TRUE(std::holds_alternative<std::monostate>(state.screen));
  EXPECT_EQ(state.surface, SurfaceType::kNone);
  EXPECT_EQ(state.initial_surface, SurfaceType::kNone);
  EXPECT_FALSE(state.open_popup.has_value());
  EXPECT_FALSE(state.popup_close_ends_request);
}

TEST(DialogStateTest, CopyPreservesFields) {
  DialogState original;
  original.rp_mode = blink::mojom::RpMode::kActive;
  original.rp_data =
      content::RelyingPartyData(u"rp.example", u"iframe.example");
  original.idps = {MakeIdp()};
  original.accounts = {MakeAccount()};
  original.screen =
      screen::Loading("idp.example", blink::mojom::RpContext::kContinue);
  original.surface = SurfaceType::kModal;
  original.initial_surface = SurfaceType::kChip;
  original.open_popup = MakePopup();
  original.popup_close_ends_request = true;

  const DialogState copy(original);
  EXPECT_EQ(copy.rp_mode, blink::mojom::RpMode::kActive);
  EXPECT_EQ(copy.rp_data.rp_for_display, u"rp.example");
  EXPECT_EQ(copy.rp_data.iframe_for_display, u"iframe.example");
  EXPECT_EQ(copy.idps, original.idps);
  EXPECT_EQ(copy.accounts, original.accounts);
  ASSERT_TRUE(std::holds_alternative<screen::Loading>(copy.screen));
  EXPECT_EQ(std::get<screen::Loading>(copy.screen),
            std::get<screen::Loading>(original.screen));
  EXPECT_EQ(copy.surface, SurfaceType::kModal);
  EXPECT_EQ(copy.initial_surface, SurfaceType::kChip);
  EXPECT_EQ(copy.open_popup, original.open_popup);
  EXPECT_TRUE(copy.popup_close_ends_request);
}

TEST(DialogStateTest, AccountChooserStartsWithoutOptionalFields) {
  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount();
  const screen::AccountChooser chooser({account});

  ASSERT_EQ(chooser.accounts.size(), 1u);
  EXPECT_EQ(chooser.accounts[0], account);
  EXPECT_EQ(chooser.idp, nullptr);
  EXPECT_TRUE(chooser.returning_accounts.empty());
  EXPECT_TRUE(chooser.login_idps.empty());
  EXPECT_FALSE(chooser.can_go_back);
  EXPECT_FALSE(chooser.offers_other_account);
  EXPECT_FALSE(chooser.has_continue_button);
  EXPECT_FALSE(chooser.rows_are_static);
}

TEST(DialogStateTest, AccountChooserSettersSetOnlyTheirOwnField) {
  // `can_go_back`, `offers_other_account`, `has_continue_button`,
  // `rows_are_static`.
  auto flags = [](const screen::AccountChooser& chooser) {
    return std::array<bool, 4>{
        chooser.can_go_back, chooser.offers_other_account,
        chooser.has_continue_button, chooser.rows_are_static};
  };
  EXPECT_EQ(flags(AnyAccountChooser().set_can_go_back(true)),
            (std::array<bool, 4>{true, false, false, false}));
  EXPECT_EQ(flags(AnyAccountChooser().set_offers_other_account(true)),
            (std::array<bool, 4>{false, true, false, false}));
  EXPECT_EQ(flags(AnyAccountChooser().set_has_continue_button(true)),
            (std::array<bool, 4>{false, false, true, false}));
  EXPECT_EQ(flags(AnyAccountChooser().set_rows_are_static(true)),
            (std::array<bool, 4>{false, false, false, true}));

  scoped_refptr<content::IdentityProviderData> idp = MakeIdp();
  scoped_refptr<content::IdentityRequestAccount> returning_account =
      MakeAccount("returning");
  const screen::AccountChooser with_idp = AnyAccountChooser().set_idp(idp);
  EXPECT_EQ(with_idp.idp, idp);
  EXPECT_TRUE(with_idp.returning_accounts.empty());
  EXPECT_TRUE(with_idp.login_idps.empty());

  const screen::AccountChooser with_returning_accounts =
      AnyAccountChooser().set_returning_accounts({returning_account});
  EXPECT_EQ(with_returning_accounts.idp, nullptr);
  ASSERT_EQ(with_returning_accounts.returning_accounts.size(), 1u);
  EXPECT_EQ(with_returning_accounts.returning_accounts[0], returning_account);
  EXPECT_TRUE(with_returning_accounts.login_idps.empty());

  const screen::AccountChooser with_login_idps =
      AnyAccountChooser().set_login_idps({idp});
  EXPECT_EQ(with_login_idps.idp, nullptr);
  EXPECT_TRUE(with_login_idps.returning_accounts.empty());
  ASSERT_EQ(with_login_idps.login_idps.size(), 1u);
  EXPECT_EQ(with_login_idps.login_idps[0], idp);
}

TEST(DialogStateTest, AccountConfirmationSettersSetOnlyTheirOwnField) {
  // `can_go_back`, `has_disclosure_text`, `has_idp_links`,
  // `account_row_confirms`, `use_container_ui`.
  auto flags = [](const screen::AccountConfirmation& confirmation) {
    return std::array<bool, 5>{
        confirmation.can_go_back, confirmation.has_disclosure_text,
        confirmation.has_idp_links, confirmation.account_row_confirms,
        confirmation.use_container_ui};
  };
  EXPECT_EQ(flags(AnyAccountConfirmation()),
            (std::array<bool, 5>{false, false, false, false, false}));
  EXPECT_EQ(flags(AnyAccountConfirmation().set_can_go_back(true)),
            (std::array<bool, 5>{true, false, false, false, false}));
  EXPECT_EQ(flags(AnyAccountConfirmation().set_has_disclosure_text(true)),
            (std::array<bool, 5>{false, true, false, false, false}));
  EXPECT_EQ(flags(AnyAccountConfirmation().set_has_idp_links(true)),
            (std::array<bool, 5>{false, false, true, false, false}));
  EXPECT_EQ(flags(AnyAccountConfirmation().set_account_row_confirms(true)),
            (std::array<bool, 5>{false, false, false, true, false}));
  EXPECT_EQ(flags(AnyAccountConfirmation().set_use_container_ui(true)),
            (std::array<bool, 5>{false, false, false, false, true}));
}

TEST(DialogStateTest, VerifyingIsShownOverNothingUnlessSet) {
  EXPECT_FALSE(AnyVerifying().shown_over.has_value());

  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount();
  const screen::Verifying verifying =
      AnyVerifying().set_shown_over(screen::AccountChooser({account}));
  ASSERT_TRUE(verifying.shown_over.has_value());
  ASSERT_EQ(verifying.shown_over->accounts.size(), 1u);
  EXPECT_EQ(verifying.shown_over->accounts[0], account);
}

TEST(DialogStateTest, ErrorHasMoreDetailsButtonReflectsErrorUrl) {
  scoped_refptr<content::IdentityProviderData> idp = MakeIdp();
  EXPECT_FALSE(
      screen::Error(idp, /*error=*/std::nullopt).has_more_details_button());
  EXPECT_FALSE(screen::Error(idp,
                             content::IdentityCredentialTokenError{
                                 .code = "access_denied", .url = GURL()})
                   .has_more_details_button());
  EXPECT_TRUE(screen::Error(idp,
                            content::IdentityCredentialTokenError{
                                .code = "access_denied",
                                .url = GURL("https://idp.example/error")})
                  .has_more_details_button());
}

TEST(DialogStateTest, IsAccountSelectionMatchesOnlySelectionScreens) {
  EXPECT_TRUE(screen::IsAccountSelection(AnyAccountChooser()));
  EXPECT_TRUE(screen::IsAccountSelection(AnyAccountConfirmation()));
  EXPECT_TRUE(screen::IsAccountSelection(AnyIdpPicker()));

  EXPECT_FALSE(screen::IsAccountSelection(std::monostate{}));
  EXPECT_FALSE(screen::IsAccountSelection(AnyLoading()));
  EXPECT_FALSE(screen::IsAccountSelection(AnyVerifying()));
  EXPECT_FALSE(screen::IsAccountSelection(AnyAutoReauthn()));
  EXPECT_FALSE(screen::IsAccountSelection(AnyIdpLoginPrompt()));
  EXPECT_FALSE(screen::IsAccountSelection(AnyError()));
}

TEST(DialogStateTest, IsSignInProgressMatchesOnlyVerifyingAndAutoReauthn) {
  EXPECT_TRUE(screen::IsSignInProgress(AnyVerifying()));
  EXPECT_TRUE(screen::IsSignInProgress(AnyAutoReauthn()));

  EXPECT_FALSE(screen::IsSignInProgress(std::monostate{}));
  EXPECT_FALSE(screen::IsSignInProgress(AnyLoading()));
  EXPECT_FALSE(screen::IsSignInProgress(AnyAccountChooser()));
  EXPECT_FALSE(screen::IsSignInProgress(AnyAccountConfirmation()));
  EXPECT_FALSE(screen::IsSignInProgress(AnyIdpPicker()));
  EXPECT_FALSE(screen::IsSignInProgress(AnyIdpLoginPrompt()));
  EXPECT_FALSE(screen::IsSignInProgress(AnyError()));
}

TEST(DialogStateTest, IsIdpSigninScreenMatchesOnlySigninEntryScreens) {
  EXPECT_TRUE(screen::IsIdpSigninScreen(AnyLoading()));
  EXPECT_TRUE(screen::IsIdpSigninScreen(AnyIdpLoginPrompt()));
  EXPECT_TRUE(screen::IsIdpSigninScreen(AnyAccountChooser()));
  EXPECT_TRUE(screen::IsIdpSigninScreen(AnyIdpPicker()));

  EXPECT_FALSE(screen::IsIdpSigninScreen(std::monostate{}));
  EXPECT_FALSE(screen::IsIdpSigninScreen(AnyAccountConfirmation()));
  EXPECT_FALSE(screen::IsIdpSigninScreen(AnyVerifying()));
  EXPECT_FALSE(screen::IsIdpSigninScreen(AnyAutoReauthn()));
  EXPECT_FALSE(screen::IsIdpSigninScreen(AnyError()));
}

}  // namespace
}  // namespace webid
