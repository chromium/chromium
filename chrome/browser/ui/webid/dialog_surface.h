// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBID_DIALOG_SURFACE_H_
#define CHROME_BROWSER_UI_WEBID_DIALOG_SURFACE_H_

#include "chrome/browser/ui/webid/dialog_state.h"
#include "chrome/browser/ui/webid/dialog_transition.h"
#include "chrome/browser/ui/webid/identity_ui_utils.h"

// The interface between the Chrome FedCM UI state and the places where a
// dialog is shown: `DialogSurface` decides what an event leads to on its
// surface and shows the screens that it is given. `GetSheetTypeForState()` is
// here because it describes what a surface shows, for metrics.

namespace webid {

// Maps `state.screen` to the `SheetType` histogram enum. A state without a
// screen yet (`std::monostate`) maps to `SheetType::kAccountSelection`.
SheetType GetSheetTypeForState(const DialogState& state);

// Cross-platform base interface for one place where a FedCM screen can be
// shown (e.g., Desktop bubble, modal, omnibox chip, ambient bubble; Android
// passive or active bottom sheet).
class DialogSurface {
 public:
  DialogSurface(const DialogSurface&) = delete;
  DialogSurface& operator=(const DialogSurface&) = delete;
  virtual ~DialogSurface();

  // Which of the places where a dialog can be shown this is.
  virtual SurfaceType GetType() const = 0;

  // Pure effect reducer for this surface. Must have no side effects.
  //
  // Events that every surface answers the same way are reduced here (e.g., a
  // confirmed account is verified and selected). The others go to the
  // protected `Reduce*()` hooks below. Every screen in the result names the
  // surface that shows it: this one, unless the hook named another.
  //
  // The caller validates `event` against `state` first: the account or IdP of
  // an event must be set, `event::AccountConfirmed` must only arrive while
  // `state.screen` is a `screen::AccountConfirmation`,
  // `event::AccountSelectedDirectly` must only arrive for an account with no
  // fields to disclose, and `event::UseOtherAccountClicked` requires at least
  // one IdP in `state.idps`.
  DialogEffects Reduce(const DialogState& state,
                       const DialogEvent& event) const;

  // Shows or updates `state.screen` on this surface. Returns
  // `ShowResult::kDeclined` if the surface declines gracefully, or
  // `ShowResult::kFailed` if the screen cannot be shown or the host was
  // destroyed while showing.
  [[nodiscard]] virtual ShowResult Show(const DialogState& state) = 0;

  // Closes the surface. If `notify_delegate` is true, notifies the host of
  // dismissal.
  virtual void Close(bool notify_delegate) = 0;

 protected:
  DialogSurface();

  // The events that surfaces answer differently. Unless noted, the default is
  // to do nothing.
  virtual DialogEffects ReduceAccountsArrived(const DialogState& state) const;
  // The user chose `event.account`, which has fields to disclose. (An account
  // with nothing to disclose never gets here: `Reduce()` verifies and selects
  // it.)
  virtual DialogEffects ReduceAccountChosenWithDisclosure(
      const DialogState& state,
      const event::AccountChosen& event) const;
  virtual DialogEffects ReduceBackClicked(const DialogState& state) const;
  // By default, shows the IdP picker if there are several IdPs and logs in to
  // the only IdP otherwise.
  virtual DialogEffects ReduceUseOtherAccountClicked(
      const DialogState& state) const;
  // By default, judges by the screen that was up when the pop-up opened
  // (`state.popup_close_ends_request`): the request ends, or `state.screen` is
  // shown again.
  virtual DialogEffects ReducePopupClosedByUser(const DialogState& state) const;
  virtual DialogEffects ReduceExpandRequested(const DialogState& state) const;

  // The steps of the request. By default the step's screen is shown on this
  // surface; a surface that cannot show it names the one that does.
  virtual DialogEffects ReduceLoadingStarted(
      const DialogState& state,
      const event::LoadingStarted& event) const;
  virtual DialogEffects ReduceAutoReauthnStarted(
      const DialogState& state,
      const event::AutoReauthnStarted& event) const;
  virtual DialogEffects ReduceIdpLoginRequired(
      const DialogState& state,
      const event::IdpLoginRequired& event) const;
  virtual DialogEffects ReduceErrorReceived(
      const DialogState& state,
      const event::ErrorReceived& event) const;
};

}  // namespace webid

#endif  // CHROME_BROWSER_UI_WEBID_DIALOG_SURFACE_H_
