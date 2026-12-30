// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webid/dialog_transition.h"

#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webid/dialog_state.h"
#include "content/public/browser/webid/dialog_controller.h"
#include "content/public/browser/webid/identity_request_account.h"
#include "content/public/common/content_features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"

namespace webid {
namespace {

using DisclosureField = content::IdentityRequestDialogDisclosureField;
using DisplayPriority = content::IdentityRequestAccount::DisplayPriority;
using LoginState = content::IdentityRequestAccount::LoginState;

scoped_refptr<content::IdentityProviderData> MakeIdp(
    const std::string& display = "idp.example",
    bool has_login_status_mismatch = false,
    bool has_filtered_out_account = false) {
  content::IdentityProviderMetadata metadata;
  metadata.config_url = GURL("https://" + display + "/fedcm.json");
  metadata.has_filtered_out_account = has_filtered_out_account;
  return base::MakeRefCounted<content::IdentityProviderData>(
      display, metadata,
      content::ClientMetadata(GURL(), GURL(), GURL(), gfx::Image()),
      blink::mojom::RpContext::kSignIn, /*format=*/std::nullopt,
      std::vector<DisclosureField>(), has_login_status_mismatch);
}

scoped_refptr<content::IdentityRequestAccount> MakeAccount(
    const std::string& id,
    std::optional<LoginState> idp_claimed = std::nullopt,
    LoginState browser_trusted = LoginState::kSignUp) {
  return base::MakeRefCounted<content::IdentityRequestAccount>(
      id, id + "@idp.example", "User", id + "@idp.example", "User", "User",
      GURL(), /*phone=*/"", /*username=*/"",
      /*potentially_approved_site_hashes=*/std::vector<std::string>(),
      /*login_hints=*/std::vector<std::string>(),
      /*domain_hints=*/std::vector<std::string>(),
      /*labels=*/std::vector<std::string>(), idp_claimed, browser_trusted);
}

TEST(DialogTransitionTest, ShouldShowIdpLinksFalseWhenFlagDisabled) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(features::kFedCmIdpLinks);

  scoped_refptr<content::IdentityProviderData> idp = MakeIdp();
  idp->idp_metadata.privacy_policy_url = GURL("https://idp.example/privacy");
  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount("a1");
  account->identity_provider = idp;
  account->fields = {DisclosureField::kEmail};

  EXPECT_FALSE(ShouldShowIdpLinks(*account));
}

TEST(DialogTransitionTest, ShouldShowIdpLinksTrueForEachKindOfLink) {
  base::test::ScopedFeatureList features(features::kFedCmIdpLinks);

  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount("a1");
  account->fields = {DisclosureField::kEmail};

  account->identity_provider = MakeIdp();
  account->identity_provider->idp_metadata.account_management_url =
      GURL("https://idp.example/manage");
  EXPECT_TRUE(ShouldShowIdpLinks(*account));

  account->identity_provider = MakeIdp();
  account->identity_provider->idp_metadata.privacy_policy_url =
      GURL("https://idp.example/privacy");
  EXPECT_TRUE(ShouldShowIdpLinks(*account));

  account->identity_provider = MakeIdp();
  account->identity_provider->idp_metadata.terms_of_service_url =
      GURL("https://idp.example/tos");
  EXPECT_TRUE(ShouldShowIdpLinks(*account));
}

TEST(DialogTransitionTest, ShouldShowIdpLinksFalseWithoutFields) {
  base::test::ScopedFeatureList features(features::kFedCmIdpLinks);

  scoped_refptr<content::IdentityProviderData> idp = MakeIdp();
  idp->idp_metadata.account_management_url = GURL("https://idp.example/manage");
  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount("a1");
  account->identity_provider = idp;

  EXPECT_FALSE(ShouldShowIdpLinks(*account));
}

TEST(DialogTransitionTest, ShouldShowIdpLinksFalseWhenUrlsEmpty) {
  base::test::ScopedFeatureList features(features::kFedCmIdpLinks);

  scoped_refptr<content::IdentityProviderData> idp = MakeIdp();
  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount("a1");
  account->identity_provider = idp;
  account->fields = {DisclosureField::kName};

  EXPECT_FALSE(ShouldShowIdpLinks(*account));
}

TEST(DialogTransitionTest, CanActiveSurfaceShowAccountChooserMultiIdpDisabled) {
  base::test::ScopedFeatureList disabled;
  disabled.InitAndDisableFeature(
      features::kFedCmActiveModeMultipleIdentityProviders);

  EXPECT_FALSE(screen::CanActiveSurfaceShowAccountChooser(0u));
  EXPECT_TRUE(screen::CanActiveSurfaceShowAccountChooser(1u));
  EXPECT_FALSE(screen::CanActiveSurfaceShowAccountChooser(2u));
}

TEST(DialogTransitionTest, CanActiveSurfaceShowAccountChooserMultiIdpEnabled) {
  base::test::ScopedFeatureList enabled(
      features::kFedCmActiveModeMultipleIdentityProviders);

  EXPECT_FALSE(screen::CanActiveSurfaceShowAccountChooser(0u));
  EXPECT_TRUE(screen::CanActiveSurfaceShowAccountChooser(1u));
  EXPECT_TRUE(screen::CanActiveSurfaceShowAccountChooser(2u));
}

TEST(DialogTransitionTest,
     ShouldConfirmPassiveAccountOnActiveFalseWhenIdpLinksDisabled) {
  base::test::ScopedFeatureList disabled;
  disabled.InitAndDisableFeature(features::kFedCmIdpLinks);

  DialogState state;
  state.idps = {MakeIdp()};
  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount("a1");
  account->fields = {DisclosureField::kEmail};

  EXPECT_FALSE(screen::ShouldConfirmPassiveAccountOnActive(state, *account));
}

TEST(DialogTransitionTest,
     ShouldConfirmPassiveAccountOnActiveTrueWithSingleIdpAndFields) {
  base::test::ScopedFeatureList enabled;
  enabled.InitWithFeatures(
      {features::kFedCmIdpLinks},
      {features::kFedCmActiveModeMultipleIdentityProviders});

  DialogState state;
  state.idps = {MakeIdp()};
  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount("a1");
  account->fields = {DisclosureField::kEmail};

  EXPECT_TRUE(screen::ShouldConfirmPassiveAccountOnActive(state, *account));
}

TEST(DialogTransitionTest,
     ShouldConfirmPassiveAccountOnActiveFalseWithoutFields) {
  base::test::ScopedFeatureList enabled(features::kFedCmIdpLinks);

  DialogState state;
  state.idps = {MakeIdp()};
  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount("a1");

  EXPECT_FALSE(screen::ShouldConfirmPassiveAccountOnActive(state, *account));
}

TEST(DialogTransitionTest,
     ShouldConfirmPassiveAccountOnActiveFalseWithMultiIdpFlagDisabled) {
  base::test::ScopedFeatureList enabled;
  enabled.InitWithFeatures(
      {features::kFedCmIdpLinks},
      {features::kFedCmActiveModeMultipleIdentityProviders});

  DialogState state;
  state.idps = {MakeIdp("idp1.example"), MakeIdp("idp2.example")};
  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount("a1");
  account->fields = {DisclosureField::kEmail};

  EXPECT_FALSE(screen::ShouldConfirmPassiveAccountOnActive(state, *account));
}

TEST(DialogTransitionTest,
     ShouldConfirmPassiveAccountOnActiveTrueWithMultiIdpFlagEnabled) {
  base::test::ScopedFeatureList enabled;
  enabled.InitWithFeatures(
      {features::kFedCmIdpLinks,
       features::kFedCmActiveModeMultipleIdentityProviders},
      {});

  DialogState state;
  state.idps = {MakeIdp("idp1.example"), MakeIdp("idp2.example")};
  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount("a1");
  account->fields = {DisclosureField::kEmail};

  EXPECT_TRUE(screen::ShouldConfirmPassiveAccountOnActive(state, *account));
}

TEST(DialogTransitionTest, NeedsLoginControlChecksMismatchOrFilteredAccount) {
  EXPECT_FALSE(NeedsLoginControl(*MakeIdp("idp.example", false, false)));
  EXPECT_TRUE(NeedsLoginControl(*MakeIdp("idp.example", true, false)));
  EXPECT_TRUE(NeedsLoginControl(*MakeIdp("idp.example", false, true)));
}

TEST(DialogTransitionTest,
     ShouldUsePermissionContainerUiFalseWhenBothFlagsDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({}, {features::kFedCmPermissionUiWithContainer,
                                     features::kFedCmIdpLinks});

  EXPECT_FALSE(ShouldUsePermissionContainerUi());
}

TEST(DialogTransitionTest,
     ShouldUsePermissionContainerUiTrueWithContainerFlag) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kFedCmPermissionUiWithContainer},
                                {features::kFedCmIdpLinks});

  EXPECT_TRUE(ShouldUsePermissionContainerUi());
}

TEST(DialogTransitionTest, ShouldUsePermissionContainerUiTrueWithIdpLinksFlag) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kFedCmIdpLinks},
                                {features::kFedCmPermissionUiWithContainer});

  EXPECT_TRUE(ShouldUsePermissionContainerUi());
}

TEST(DialogTransitionTest, IsIdpClaimedElseBrowserSignInPrefersIdpClaim) {
  scoped_refptr<content::IdentityRequestAccount>
      claimed_sign_up_browser_sign_in =
          MakeAccount("a1", LoginState::kSignUp, LoginState::kSignIn);
  EXPECT_FALSE(IsIdpClaimedElseBrowserSignIn(*claimed_sign_up_browser_sign_in));

  scoped_refptr<content::IdentityRequestAccount> unclaimed_browser_sign_in =
      MakeAccount("a2", std::nullopt, LoginState::kSignIn);
  EXPECT_TRUE(IsIdpClaimedElseBrowserSignIn(*unclaimed_browser_sign_in));

  scoped_refptr<content::IdentityRequestAccount> unclaimed_browser_sign_up =
      MakeAccount("a3", std::nullopt, LoginState::kSignUp);
  EXPECT_FALSE(IsIdpClaimedElseBrowserSignIn(*unclaimed_browser_sign_up));

  scoped_refptr<content::IdentityRequestAccount>
      claimed_sign_in_browser_sign_up =
          MakeAccount("a4", LoginState::kSignIn, LoginState::kSignUp);
  EXPECT_TRUE(IsIdpClaimedElseBrowserSignIn(*claimed_sign_in_browser_sign_up));

  scoped_refptr<content::IdentityRequestAccount> both_sign_up =
      MakeAccount("a5", LoginState::kSignUp, LoginState::kSignUp);
  EXPECT_FALSE(IsIdpClaimedElseBrowserSignIn(*both_sign_up));
}

TEST(DialogTransitionTest, NewAccountsOfFiltersByDisplayPriority) {
  scoped_refptr<content::IdentityRequestAccount> new1 = MakeAccount("a1");
  new1->display_priority = DisplayPriority::kNew;
  scoped_refptr<content::IdentityRequestAccount> regular = MakeAccount("a2");
  regular->display_priority = DisplayPriority::kRegular;
  scoped_refptr<content::IdentityRequestAccount> new2 = MakeAccount("a3");
  new2->display_priority = DisplayPriority::kNew;

  const std::vector<scoped_refptr<content::IdentityRequestAccount>> result =
      NewAccountsOf({new1, regular, new2});
  ASSERT_EQ(result.size(), 2u);
  EXPECT_EQ(result[0], new1);
  EXPECT_EQ(result[1], new2);
}

TEST(DialogTransitionTest,
     CountAccountsOrMismatchesSumsAccountsAndMismatchIdps) {
  DialogState state;
  state.idps = {MakeIdp("idp1.example", /*has_login_status_mismatch=*/false,
                        /*has_filtered_out_account=*/true),
                MakeIdp("idp2.example", /*has_login_status_mismatch=*/true),
                MakeIdp("idp3.example", /*has_login_status_mismatch=*/true)};
  state.accounts = {MakeAccount("a1")};

  EXPECT_EQ(CountAccountsOrMismatches(state), 3u);
}

TEST(DialogTransitionTest, ErrorReceivedEqualityComparesIdpAndError) {
  scoped_refptr<content::IdentityProviderData> idp1 = MakeIdp("idp1.example");
  scoped_refptr<content::IdentityProviderData> idp2 = MakeIdp("idp2.example");
  content::IdentityCredentialTokenError err1{
      .code = "invalid_request", .url = GURL("https://idp1.example/help")};
  content::IdentityCredentialTokenError err_diff_code{
      .code = "server_error", .url = GURL("https://idp1.example/help")};
  content::IdentityCredentialTokenError err_diff_url{
      .code = "invalid_request", .url = GURL("https://idp1.example/other")};
  content::IdentityCredentialTokenError err_empty_url{.code = "invalid_request",
                                                      .url = GURL()};

  const event::ErrorReceived a(idp1, err1);
  const event::ErrorReceived same(idp1, err1);
  const event::ErrorReceived diff_code(idp1, err_diff_code);
  const event::ErrorReceived diff_url(idp1, err_diff_url);
  const event::ErrorReceived diff_idp(idp2, err1);
  const event::ErrorReceived empty_url(idp1, err_empty_url);
  const event::ErrorReceived no_error(idp1, std::nullopt);
  const event::ErrorReceived no_error_same(idp1, std::nullopt);

  EXPECT_EQ(a, same);
  EXPECT_EQ(no_error, no_error_same);
  EXPECT_NE(a, diff_code);
  EXPECT_NE(a, diff_url);
  EXPECT_NE(a, diff_idp);
  EXPECT_NE(empty_url, no_error);
}

TEST(DialogTransitionTest, ShowScreenClosesCurrentSurfaceUnlessToldNotTo) {
  const screen::IdpPicker picker(/*can_go_back=*/false);

  const effect::ShowScreen default_close(picker, SurfaceType::kModal);
  EXPECT_EQ(default_close.surface, SurfaceType::kModal);
  EXPECT_TRUE(default_close.close_current_surface);

  const effect::ShowScreen keep_open =
      effect::ShowScreen(picker, SurfaceType::kModal)
          .set_close_current_surface(false);
  EXPECT_EQ(keep_open.surface, SurfaceType::kModal);
  EXPECT_FALSE(keep_open.close_current_surface);
}

TEST(DialogTransitionTest,
     ReopenAccountsOnClosesCurrentSurfaceUnlessToldNotTo) {
  const effect::ReopenAccountsOn default_close(SurfaceType::kModal);
  EXPECT_EQ(default_close.surface, SurfaceType::kModal);
  EXPECT_TRUE(default_close.close_current_surface);

  const effect::ReopenAccountsOn keep_open =
      effect::ReopenAccountsOn(SurfaceType::kModal)
          .set_close_current_surface(false);
  EXPECT_EQ(keep_open.surface, SurfaceType::kModal);
  EXPECT_FALSE(keep_open.close_current_surface);
}

TEST(DialogTransitionTest, ReshowAccountSelectionOrDismissReshowsSelection) {
  DialogState state;
  state.screen = screen::IdpPicker(/*can_go_back=*/true);

  const DialogEffects effects = ReshowAccountSelectionOrDismiss(state);
  ASSERT_EQ(effects.size(), 1u);
  const auto* show = std::get_if<effect::ShowScreen>(&effects[0]);
  ASSERT_NE(show, nullptr);
  const auto* picker = std::get_if<screen::IdpPicker>(&show->screen);
  ASSERT_NE(picker, nullptr);
  EXPECT_TRUE(picker->can_go_back);
  EXPECT_FALSE(show->surface.has_value());
}

TEST(DialogTransitionTest, ReshowAccountSelectionOrDismissDismissesOtherwise) {
  DialogState state;
  state.screen = screen::IdpLoginPrompt(MakeIdp());

  const DialogEffects effects = ReshowAccountSelectionOrDismiss(state);
  ASSERT_EQ(effects.size(), 1u);
  const auto* dismiss = std::get_if<effect::Dismiss>(&effects[0]);
  ASSERT_NE(dismiss, nullptr);
  EXPECT_EQ(dismiss->reason,
            content::webid::DialogController::DismissReason::kOther);
}

}  // namespace
}  // namespace webid
