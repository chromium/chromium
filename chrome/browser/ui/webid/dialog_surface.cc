// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webid/dialog_surface.h"

#include <utility>
#include <variant>

#include "base/check.h"
#include "base/memory/scoped_refptr.h"
#include "chrome/browser/ui/webid/dialog_state.h"
#include "chrome/browser/ui/webid/dialog_transition.h"
#include "chrome/browser/ui/webid/identity_ui_utils.h"
#include "content/public/browser/webid/dialog_controller.h"
#include "content/public/browser/webid/identity_request_account.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

namespace webid {

namespace {

using SelectedBy = screen::Verifying::SelectedBy;

// Returns the effects that sign in with `account`: the verifying screen, then
// the selection.
DialogEffects VerifyAndSelect(
    scoped_refptr<content::IdentityRequestAccount> account,
    SelectedBy selected_by) {
  CHECK(account);
  return {
      effect::ShowScreen(screen::Verifying(account, selected_by)),
      effect::SelectAccount(std::move(account)),
  };
}

}  // namespace

SheetType GetSheetTypeForState(const DialogState& state) {
  return std::visit(
      absl::Overload{
          [](const std::monostate&) { return SheetType::kAccountSelection; },
          [](const screen::Loading&) { return SheetType::kLoading; },
          [](const screen::AccountChooser&) {
            return SheetType::kAccountSelection;
          },
          [](const screen::AccountConfirmation&) {
            return SheetType::kAccountSelection;
          },
          [](const screen::IdpPicker&) { return SheetType::kAccountSelection; },
          [](const screen::Verifying&) { return SheetType::kVerifying; },
          [](const screen::AutoReauthn&) { return SheetType::kAutoReauthn; },
          [](const screen::IdpLoginPrompt&) {
            return SheetType::kSignInToIdpStatic;
          },
          [](const screen::Error&) { return SheetType::kSignInError; },
      },
      state.screen);
}

DialogSurface::DialogSurface() = default;

DialogSurface::~DialogSurface() = default;

DialogEffects DialogSurface::Reduce(const DialogState& state,
                                    const DialogEvent& event) const {
  DialogEffects effects = std::visit(
      absl::Overload{
          // Events that surfaces answer differently.
          [&](const event::AccountsArrived&) {
            return ReduceAccountsArrived(state);
          },
          [&](const event::AccountChosen& e) {
            CHECK(e.account);
            // An account with nothing to disclose is signed in right away.
            return e.account->fields.empty()
                       ? VerifyAndSelect(e.account, SelectedBy::kUserOnScreen)
                       : ReduceAccountChosenWithDisclosure(state, e);
          },
          [&](const event::BackClicked&) { return ReduceBackClicked(state); },
          [&](const event::UseOtherAccountClicked&) {
            return ReduceUseOtherAccountClicked(state);
          },
          [&](const event::PopupClosedByUser&) {
            return ReducePopupClosedByUser(state);
          },
          [&](const event::ExpandRequested&) {
            return ReduceExpandRequested(state);
          },
          [&](const event::LoadingStarted& e) {
            return ReduceLoadingStarted(state, e);
          },
          [&](const event::AutoReauthnStarted& e) {
            return ReduceAutoReauthnStarted(state, e);
          },
          [&](const event::IdpLoginRequired& e) {
            return ReduceIdpLoginRequired(state, e);
          },
          [&](const event::ErrorReceived& e) {
            return ReduceErrorReceived(state, e);
          },

          // Events that every surface answers the same way.
          [&](const event::AccountConfirmed&) {
            const auto* confirmation =
                std::get_if<screen::AccountConfirmation>(&state.screen);
            CHECK(confirmation);
            return VerifyAndSelect(confirmation->account,
                                   SelectedBy::kUserOnScreen);
          },
          [](const event::AccountSelectedDirectly& e) {
            CHECK(e.account);
            CHECK(e.account->fields.empty());
            return VerifyAndSelect(e.account, SelectedBy::kView);
          },
          [&](const event::IdpChosen& e) -> DialogEffects {
            CHECK(e.idp);
            return {effect::LoginToIdP(
                e.idp, /*can_append_hints=*/std::holds_alternative<
                    screen::IdpLoginPrompt>(state.screen))};
          },
          [](const event::ErrorAcknowledged& e) -> DialogEffects {
            return {effect::AcknowledgeError(e.more_details)};
          },
          [](const event::Dismissed& e) -> DialogEffects {
            return {effect::Dismiss(e.reason)};
          },
          [](const event::LinkClicked& e) -> DialogEffects {
            return {effect::OpenUrl(e.link_type, e.url)};
          },
          // `ChromeDialogController` moves the accounts to another surface
          // itself.
          [](const event::SurfaceWithdrawn&) -> DialogEffects { return {}; },
      },
      event);
  // A screen whose effect names no surface is shown on this one.
  for (DialogEffect& effect : effects) {
    auto* show = std::get_if<effect::ShowScreen>(&effect);
    if (show && !show->surface) {
      show->surface = GetType();
    }
  }
  return effects;
}

DialogEffects DialogSurface::ReduceAccountsArrived(
    const DialogState& state) const {
  return {};
}

DialogEffects DialogSurface::ReduceAccountChosenWithDisclosure(
    const DialogState& state,
    const event::AccountChosen& event) const {
  return {};
}

DialogEffects DialogSurface::ReduceBackClicked(const DialogState& state) const {
  return {};
}

DialogEffects DialogSurface::ReduceUseOtherAccountClicked(
    const DialogState& state) const {
  CHECK(!state.idps.empty());
  if (state.idps.size() > 1u) {
    return {effect::ShowScreen(screen::IdpPicker(/*can_go_back=*/true))};
  }
  return {effect::LoginToIdP(state.idps[0], /*can_append_hints=*/false)};
}

DialogEffects DialogSurface::ReducePopupClosedByUser(
    const DialogState& state) const {
  if (state.popup_close_ends_request) {
    return {effect::Dismiss(
        content::webid::DialogController::DismissReason::kOther)};
  }
  return {effect::ShowScreen(state.screen)};
}

DialogEffects DialogSurface::ReduceExpandRequested(
    const DialogState& state) const {
  return {};
}

DialogEffects DialogSurface::ReduceLoadingStarted(
    const DialogState& state,
    const event::LoadingStarted& event) const {
  return {effect::ShowScreen(
      screen::Loading(event.idp_for_display, event.rp_context))};
}

DialogEffects DialogSurface::ReduceAutoReauthnStarted(
    const DialogState& state,
    const event::AutoReauthnStarted& event) const {
  return {effect::ShowScreen(screen::AutoReauthn(event.account))};
}

DialogEffects DialogSurface::ReduceIdpLoginRequired(
    const DialogState& state,
    const event::IdpLoginRequired& event) const {
  return {effect::ShowScreen(screen::IdpLoginPrompt(event.idp))};
}

DialogEffects DialogSurface::ReduceErrorReceived(
    const DialogState& state,
    const event::ErrorReceived& event) const {
  return {effect::ShowScreen(screen::Error(event.idp, event.error))};
}

}  // namespace webid
