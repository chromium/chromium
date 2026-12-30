// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webid/dialog_surface.h"

#include <cstddef>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "chrome/browser/ui/webid/dialog_state.h"
#include "chrome/browser/ui/webid/dialog_transition.h"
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
    const std::string& id) {
  return base::MakeRefCounted<content::IdentityRequestAccount>(
      id, id + "@idp.example", "User", id + "@idp.example", "User", "User",
      GURL(), /*phone=*/"", /*username=*/"",
      /*potentially_approved_site_hashes=*/std::vector<std::string>(),
      /*login_hints=*/std::vector<std::string>(),
      /*domain_hints=*/std::vector<std::string>(),
      /*labels=*/std::vector<std::string>());
}

template <typename ScreenT>
const ScreenT* GetShowScreen(const DialogEffects& effects,
                             size_t index,
                             SurfaceType expected_surface) {
  if (index >= effects.size()) {
    ADD_FAILURE() << "Index " << index << " out of bounds for "
                  << effects.size() << " effects";
    return nullptr;
  }
  const auto* show = std::get_if<effect::ShowScreen>(&effects[index]);
  if (!show) {
    ADD_FAILURE() << "Effect at index " << index << " is not ShowScreen";
    return nullptr;
  }
  EXPECT_EQ(show->surface, expected_surface);
  return std::get_if<ScreenT>(&show->screen);
}

void ExpectVerifyAndSelect(
    const DialogEffects& effects,
    SurfaceType expected_surface,
    const content::IdentityRequestAccount* expected_account,
    screen::Verifying::SelectedBy expected_selected_by) {
  ASSERT_EQ(effects.size(), 2u);
  const auto* verifying =
      GetShowScreen<screen::Verifying>(effects, 0u, expected_surface);
  ASSERT_NE(verifying, nullptr);
  EXPECT_EQ(verifying->account.get(), expected_account);
  EXPECT_EQ(verifying->selected_by, expected_selected_by);

  const auto* select = std::get_if<effect::SelectAccount>(&effects[1]);
  ASSERT_NE(select, nullptr);
  EXPECT_EQ(select->account.get(), expected_account);
}

class TestDialogSurface : public DialogSurface {
 public:
  explicit TestDialogSurface(SurfaceType surface_type = SurfaceType::kBubble)
      : surface_type_(surface_type) {}

  SurfaceType GetType() const override { return surface_type_; }
  ShowResult Show(const DialogState& state) override {
    return ShowResult::kShown;
  }
  void Close(bool notify_delegate) override {}

  void set_loading_target_override(std::optional<SurfaceType> target) {
    loading_target_override_ = target;
  }
  void set_expand_target_override(std::optional<SurfaceType> target) {
    expand_target_override_ = target;
  }

 protected:
  DialogEffects ReduceLoadingStarted(
      const DialogState& state,
      const event::LoadingStarted& event) const override {
    if (loading_target_override_) {
      return {effect::ShowScreen(
          screen::Loading(event.idp_for_display, event.rp_context),
          *loading_target_override_)};
    }
    return DialogSurface::ReduceLoadingStarted(state, event);
  }

  DialogEffects ReduceExpandRequested(const DialogState& state) const override {
    if (expand_target_override_) {
      return {effect::ReopenAccountsOn(*expand_target_override_)
                  .set_close_current_surface(false)};
    }
    return DialogSurface::ReduceExpandRequested(state);
  }

 private:
  SurfaceType surface_type_;
  std::optional<SurfaceType> loading_target_override_;
  std::optional<SurfaceType> expand_target_override_;
};

TEST(DialogSurfaceTest, GetSheetTypeForStateMapsAllScreens) {
  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount("a1");
  scoped_refptr<content::IdentityProviderData> idp = MakeIdp();

  DialogState state;
  EXPECT_EQ(GetSheetTypeForState(state), SheetType::kAccountSelection);

  state.screen =
      screen::Loading("idp.example", blink::mojom::RpContext::kSignIn);
  EXPECT_EQ(GetSheetTypeForState(state), SheetType::kLoading);

  state.screen = screen::AccountChooser({account});
  EXPECT_EQ(GetSheetTypeForState(state), SheetType::kAccountSelection);

  state.screen = screen::AccountConfirmation(account);
  EXPECT_EQ(GetSheetTypeForState(state), SheetType::kAccountSelection);

  state.screen = screen::IdpPicker(/*can_go_back=*/false);
  EXPECT_EQ(GetSheetTypeForState(state), SheetType::kAccountSelection);

  state.screen =
      screen::Verifying(account, screen::Verifying::SelectedBy::kUserOnScreen);
  EXPECT_EQ(GetSheetTypeForState(state), SheetType::kVerifying);

  state.screen = screen::AutoReauthn(account);
  EXPECT_EQ(GetSheetTypeForState(state), SheetType::kAutoReauthn);

  state.screen = screen::IdpLoginPrompt(idp);
  EXPECT_EQ(GetSheetTypeForState(state), SheetType::kSignInToIdpStatic);

  state.screen = screen::Error(idp, /*error=*/std::nullopt);
  EXPECT_EQ(GetSheetTypeForState(state), SheetType::kSignInError);
}

TEST(DialogSurfaceTest, ReduceStampsSurfaceTypeOnUnsetShowScreen) {
  TestDialogSurface surface(SurfaceType::kModal);
  DialogState state;

  const DialogEffects effects = surface.Reduce(
      state,
      event::LoadingStarted("idp.example", blink::mojom::RpContext::kContinue));
  ASSERT_EQ(effects.size(), 1u);
  const auto* loading =
      GetShowScreen<screen::Loading>(effects, 0u, SurfaceType::kModal);
  ASSERT_NE(loading, nullptr);
  EXPECT_EQ(*loading,
            screen::Loading("idp.example", blink::mojom::RpContext::kContinue));
}

TEST(DialogSurfaceTest, ReducePreservesExplicitTargetSurfaceOnShowScreen) {
  TestDialogSurface surface(SurfaceType::kBubble);
  surface.set_loading_target_override(SurfaceType::kModal);
  DialogState state;

  const DialogEffects effects = surface.Reduce(
      state,
      event::LoadingStarted("idp.example", blink::mojom::RpContext::kContinue));
  ASSERT_EQ(effects.size(), 1u);
  const auto* loading =
      GetShowScreen<screen::Loading>(effects, 0u, SurfaceType::kModal);
  ASSERT_NE(loading, nullptr);
  EXPECT_EQ(*loading,
            screen::Loading("idp.example", blink::mojom::RpContext::kContinue));
}

TEST(DialogSurfaceTest, ReduceAutoReauthnStartedShowsScreenOnOwnSurface) {
  TestDialogSurface surface(SurfaceType::kPassiveSheet);
  DialogState state;
  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount("a1");

  const DialogEffects effects =
      surface.Reduce(state, event::AutoReauthnStarted(account));
  ASSERT_EQ(effects.size(), 1u);
  const auto* auto_reauthn = GetShowScreen<screen::AutoReauthn>(
      effects, 0u, SurfaceType::kPassiveSheet);
  ASSERT_NE(auto_reauthn, nullptr);
  EXPECT_EQ(auto_reauthn->account, account);
}

TEST(DialogSurfaceTest, ReduceIdpLoginRequiredShowsScreenOnOwnSurface) {
  TestDialogSurface surface(SurfaceType::kPassiveSheet);
  DialogState state;
  scoped_refptr<content::IdentityProviderData> idp = MakeIdp();

  const DialogEffects effects =
      surface.Reduce(state, event::IdpLoginRequired(idp));
  ASSERT_EQ(effects.size(), 1u);
  const auto* prompt = GetShowScreen<screen::IdpLoginPrompt>(
      effects, 0u, SurfaceType::kPassiveSheet);
  ASSERT_NE(prompt, nullptr);
  EXPECT_EQ(prompt->idp, idp);
}

TEST(DialogSurfaceTest, ReduceErrorReceivedShowsScreenOnOwnSurface) {
  TestDialogSurface surface(SurfaceType::kPassiveSheet);
  DialogState state;
  scoped_refptr<content::IdentityProviderData> idp = MakeIdp();
  content::IdentityCredentialTokenError token_error{
      .code = "access_denied", .url = GURL("https://idp.example/error")};

  const DialogEffects effects =
      surface.Reduce(state, event::ErrorReceived(idp, token_error));
  ASSERT_EQ(effects.size(), 1u);
  const auto* error =
      GetShowScreen<screen::Error>(effects, 0u, SurfaceType::kPassiveSheet);
  ASSERT_NE(error, nullptr);
  EXPECT_EQ(error->idp, idp);
  ASSERT_TRUE(error->error.has_value());
  EXPECT_EQ(error->error->code, "access_denied");
  EXPECT_TRUE(error->has_more_details_button());
}

TEST(DialogSurfaceTest, ReduceErrorReceivedOmitsMoreDetailsWhenErrorNullopt) {
  TestDialogSurface surface(SurfaceType::kPassiveSheet);
  DialogState state;
  scoped_refptr<content::IdentityProviderData> idp = MakeIdp();

  const DialogEffects effects =
      surface.Reduce(state, event::ErrorReceived(idp, /*error=*/std::nullopt));
  ASSERT_EQ(effects.size(), 1u);
  const auto* error =
      GetShowScreen<screen::Error>(effects, 0u, SurfaceType::kPassiveSheet);
  ASSERT_NE(error, nullptr);
  EXPECT_FALSE(error->error.has_value());
  EXPECT_FALSE(error->has_more_details_button());
}

TEST(DialogSurfaceTest, ReduceErrorReceivedOmitsMoreDetailsWhenUrlEmpty) {
  TestDialogSurface surface(SurfaceType::kPassiveSheet);
  DialogState state;
  scoped_refptr<content::IdentityProviderData> idp = MakeIdp();

  const DialogEffects effects = surface.Reduce(
      state,
      event::ErrorReceived(idp, content::IdentityCredentialTokenError{
                                    .code = "access_denied", .url = GURL()}));
  ASSERT_EQ(effects.size(), 1u);
  const auto* error =
      GetShowScreen<screen::Error>(effects, 0u, SurfaceType::kPassiveSheet);
  ASSERT_NE(error, nullptr);
  ASSERT_TRUE(error->error.has_value());
  EXPECT_FALSE(error->has_more_details_button());
}

TEST(DialogSurfaceTest, ReduceAccountChosenWithoutDisclosureSelectsAccount) {
  TestDialogSurface surface(SurfaceType::kBubble);
  DialogState state;
  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount("a1");
  ASSERT_TRUE(account->fields.empty());

  const DialogEffects effects =
      surface.Reduce(state, event::AccountChosen(account));
  ExpectVerifyAndSelect(effects, SurfaceType::kBubble, account.get(),
                        screen::Verifying::SelectedBy::kUserOnScreen);
}

TEST(DialogSurfaceTest, ReduceAccountChosenWithDisclosureDefaultIsNoOp) {
  TestDialogSurface surface;
  DialogState state;
  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount("a1");
  account->fields = {content::IdentityRequestDialogDisclosureField::kEmail};

  EXPECT_TRUE(surface.Reduce(state, event::AccountChosen(account)).empty());
}

TEST(DialogSurfaceTest, ReduceAccountConfirmedSelectsAccountOfConfirmation) {
  TestDialogSurface surface(SurfaceType::kModal);
  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount("a1");
  DialogState state;
  state.screen = screen::AccountConfirmation(account);

  const DialogEffects effects =
      surface.Reduce(state, event::AccountConfirmed{});
  ExpectVerifyAndSelect(effects, SurfaceType::kModal, account.get(),
                        screen::Verifying::SelectedBy::kUserOnScreen);
}

TEST(DialogSurfaceTest, ReduceAccountSelectedDirectlyUsesViewSelectedBy) {
  TestDialogSurface surface(SurfaceType::kChip);
  DialogState state;
  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount("a1");

  const DialogEffects effects =
      surface.Reduce(state, event::AccountSelectedDirectly(account));
  ExpectVerifyAndSelect(effects, SurfaceType::kChip, account.get(),
                        screen::Verifying::SelectedBy::kView);
}

TEST(DialogSurfaceTest, ReduceUseOtherAccountClickedSingleIdpLogsInDirectly) {
  TestDialogSurface surface(SurfaceType::kModal);
  DialogState state;
  scoped_refptr<content::IdentityProviderData> idp = MakeIdp("idp1.example");
  state.idps = {idp};

  const DialogEffects effects =
      surface.Reduce(state, event::UseOtherAccountClicked{});
  ASSERT_EQ(effects.size(), 1u);
  const auto* login = std::get_if<effect::LoginToIdP>(&effects[0]);
  ASSERT_NE(login, nullptr);
  EXPECT_EQ(login->idp, idp);
  EXPECT_FALSE(login->can_append_hints);
}

TEST(DialogSurfaceTest, ReduceUseOtherAccountClickedMultipleIdpsShowsPicker) {
  TestDialogSurface surface(SurfaceType::kModal);
  DialogState state;
  state.idps = {MakeIdp("idp1.example"), MakeIdp("idp2.example")};

  const DialogEffects effects =
      surface.Reduce(state, event::UseOtherAccountClicked{});
  ASSERT_EQ(effects.size(), 1u);
  const auto* picker =
      GetShowScreen<screen::IdpPicker>(effects, 0u, SurfaceType::kModal);
  ASSERT_NE(picker, nullptr);
  EXPECT_TRUE(picker->can_go_back);
}

TEST(DialogSurfaceTest, ReduceIdpChosenFromLoginPromptAppendsHints) {
  TestDialogSurface surface(SurfaceType::kBubble);
  scoped_refptr<content::IdentityProviderData> idp = MakeIdp("idp1.example");
  DialogState state;
  state.screen = screen::IdpLoginPrompt(idp);

  const DialogEffects effects = surface.Reduce(state, event::IdpChosen(idp));
  ASSERT_EQ(effects.size(), 1u);
  const auto* login = std::get_if<effect::LoginToIdP>(&effects[0]);
  ASSERT_NE(login, nullptr);
  EXPECT_EQ(login->idp, idp);
  EXPECT_TRUE(login->can_append_hints);
}

TEST(DialogSurfaceTest, ReduceIdpChosenFromChooserDoesNotAppendHints) {
  TestDialogSurface surface(SurfaceType::kBubble);
  scoped_refptr<content::IdentityProviderData> idp = MakeIdp("idp1.example");
  DialogState state;
  state.screen = screen::AccountChooser({MakeAccount("a1")});

  const DialogEffects effects = surface.Reduce(state, event::IdpChosen(idp));
  ASSERT_EQ(effects.size(), 1u);
  const auto* login = std::get_if<effect::LoginToIdP>(&effects[0]);
  ASSERT_NE(login, nullptr);
  EXPECT_EQ(login->idp, idp);
  EXPECT_FALSE(login->can_append_hints);
}

TEST(DialogSurfaceTest, ReduceErrorAcknowledgedGotItEmitsAcknowledgeError) {
  TestDialogSurface surface;
  DialogState state;

  const DialogEffects effects =
      surface.Reduce(state, event::ErrorAcknowledged(/*more_details=*/false));
  ASSERT_EQ(effects.size(), 1u);
  const auto* ack = std::get_if<effect::AcknowledgeError>(&effects[0]);
  ASSERT_NE(ack, nullptr);
  EXPECT_FALSE(ack->more_details);
}

TEST(DialogSurfaceTest,
     ReduceErrorAcknowledgedMoreDetailsEmitsAcknowledgeError) {
  TestDialogSurface surface;
  DialogState state;

  const DialogEffects effects =
      surface.Reduce(state, event::ErrorAcknowledged(/*more_details=*/true));
  ASSERT_EQ(effects.size(), 1u);
  const auto* ack = std::get_if<effect::AcknowledgeError>(&effects[0]);
  ASSERT_NE(ack, nullptr);
  EXPECT_TRUE(ack->more_details);
}

TEST(DialogSurfaceTest, ReduceDismissedEmitsDismissEffect) {
  TestDialogSurface surface;
  DialogState state;

  const DialogEffects effects = surface.Reduce(
      state,
      event::Dismissed(
          content::webid::DialogController::DismissReason::kCloseButton));
  ASSERT_EQ(effects.size(), 1u);
  const auto* dismiss = std::get_if<effect::Dismiss>(&effects[0]);
  ASSERT_NE(dismiss, nullptr);
  EXPECT_EQ(dismiss->reason,
            content::webid::DialogController::DismissReason::kCloseButton);
}

TEST(DialogSurfaceTest, ReduceLinkClickedEmitsOpenUrlEffect) {
  TestDialogSurface surface;
  DialogState state;
  const GURL url("https://idp.example/tos");

  const DialogEffects effects = surface.Reduce(
      state,
      event::LinkClicked(
          content::webid::DialogController::LinkType::TERMS_OF_SERVICE, url));
  ASSERT_EQ(effects.size(), 1u);
  const auto* open_url = std::get_if<effect::OpenUrl>(&effects[0]);
  ASSERT_NE(open_url, nullptr);
  EXPECT_EQ(open_url->link_type,
            content::webid::DialogController::LinkType::TERMS_OF_SERVICE);
  EXPECT_EQ(open_url->url, url);
}

TEST(DialogSurfaceTest, ReduceExpandRequestedDefaultIsNoOp) {
  TestDialogSurface surface;
  DialogState state;
  EXPECT_TRUE(surface.Reduce(state, event::ExpandRequested{}).empty());
}

TEST(DialogSurfaceTest, ReduceExpandRequestedOverrideEmitsReopenAccountsOn) {
  TestDialogSurface surface(SurfaceType::kChip);
  surface.set_expand_target_override(SurfaceType::kModal);
  DialogState state;

  const DialogEffects effects = surface.Reduce(state, event::ExpandRequested{});
  ASSERT_EQ(effects.size(), 1u);
  const auto* reopen = std::get_if<effect::ReopenAccountsOn>(&effects[0]);
  ASSERT_NE(reopen, nullptr);
  EXPECT_EQ(reopen->surface, SurfaceType::kModal);
  EXPECT_FALSE(reopen->close_current_surface);
}

TEST(DialogSurfaceTest, ReducePopupClosedByUserEndsRequestIfStateSaysSo) {
  TestDialogSurface surface;
  DialogState state;
  state.screen = screen::IdpPicker(/*can_go_back=*/false);
  state.popup_close_ends_request = true;

  const DialogEffects effects =
      surface.Reduce(state, event::PopupClosedByUser{});
  ASSERT_EQ(effects.size(), 1u);
  const auto* dismiss = std::get_if<effect::Dismiss>(&effects[0]);
  ASSERT_NE(dismiss, nullptr);
  EXPECT_EQ(dismiss->reason,
            content::webid::DialogController::DismissReason::kOther);
}

TEST(DialogSurfaceTest, ReducePopupClosedByUserReshowsScreenOtherwise) {
  TestDialogSurface surface(SurfaceType::kModal);
  scoped_refptr<content::IdentityProviderData> idp = MakeIdp();
  DialogState state;
  state.screen = screen::IdpLoginPrompt(idp);
  state.popup_close_ends_request = false;

  const DialogEffects effects =
      surface.Reduce(state, event::PopupClosedByUser{});
  ASSERT_EQ(effects.size(), 1u);
  const auto* prompt =
      GetShowScreen<screen::IdpLoginPrompt>(effects, 0u, SurfaceType::kModal);
  ASSERT_NE(prompt, nullptr);
  EXPECT_EQ(prompt->idp, idp);
}

TEST(DialogSurfaceTest, UnhandledEventsReturnEmptyEffects) {
  TestDialogSurface surface;
  DialogState state;

  EXPECT_TRUE(surface.Reduce(state, event::AccountsArrived{}).empty());
  EXPECT_TRUE(surface.Reduce(state, event::BackClicked{}).empty());
  EXPECT_TRUE(surface.Reduce(state, event::SurfaceWithdrawn{}).empty());
}

class HookDispatchSurface : public TestDialogSurface {
 public:
  HookDispatchSurface() : TestDialogSurface(SurfaceType::kBubble) {}

 protected:
  DialogEffects ReduceAccountsArrived(const DialogState&) const override {
    return {effect::ShowScreen(screen::AccountChooser({}))};
  }
  DialogEffects ReduceAccountChosenWithDisclosure(
      const DialogState&,
      const event::AccountChosen& event) const override {
    return {effect::ShowScreen(screen::AccountConfirmation(event.account))};
  }
  DialogEffects ReduceBackClicked(const DialogState&) const override {
    return {effect::ShowScreen(screen::IdpPicker(/*can_go_back=*/false))};
  }
  DialogEffects ReducePopupClosedByUser(const DialogState&) const override {
    return {effect::Dismiss(
        content::webid::DialogController::DismissReason::kCloseButton)};
  }
};

TEST(DialogSurfaceTest, ReduceDispatchesAccountsArrivedHook) {
  HookDispatchSurface surface;
  DialogState state;

  const DialogEffects effects = surface.Reduce(state, event::AccountsArrived{});
  ASSERT_EQ(effects.size(), 1u);
  EXPECT_NE(
      GetShowScreen<screen::AccountChooser>(effects, 0u, SurfaceType::kBubble),
      nullptr);
}

TEST(DialogSurfaceTest, ReduceDispatchesAccountChosenWithDisclosureHook) {
  HookDispatchSurface surface;
  DialogState state;
  scoped_refptr<content::IdentityRequestAccount> account = MakeAccount("a1");
  account->fields = {content::IdentityRequestDialogDisclosureField::kEmail};

  const DialogEffects effects =
      surface.Reduce(state, event::AccountChosen(account));
  ASSERT_EQ(effects.size(), 1u);
  const auto* confirmation = GetShowScreen<screen::AccountConfirmation>(
      effects, 0u, SurfaceType::kBubble);
  ASSERT_NE(confirmation, nullptr);
  EXPECT_EQ(confirmation->account, account);
}

TEST(DialogSurfaceTest, ReduceDispatchesBackClickedHook) {
  HookDispatchSurface surface;
  DialogState state;

  const DialogEffects effects = surface.Reduce(state, event::BackClicked{});
  ASSERT_EQ(effects.size(), 1u);
  EXPECT_NE(GetShowScreen<screen::IdpPicker>(effects, 0u, SurfaceType::kBubble),
            nullptr);
}

TEST(DialogSurfaceTest, ReduceDispatchesPopupClosedByUserHook) {
  HookDispatchSurface surface;
  DialogState state;

  const DialogEffects effects =
      surface.Reduce(state, event::PopupClosedByUser{});
  ASSERT_EQ(effects.size(), 1u);
  const auto* dismiss = std::get_if<effect::Dismiss>(&effects[0]);
  ASSERT_NE(dismiss, nullptr);
  EXPECT_EQ(dismiss->reason,
            content::webid::DialogController::DismissReason::kCloseButton);
}

}  // namespace
}  // namespace webid
