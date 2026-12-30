// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBID_DIALOG_TRANSITION_H_
#define CHROME_BROWSER_UI_WEBID_DIALOG_TRANSITION_H_

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "chrome/browser/ui/webid/dialog_state.h"
#include "content/public/browser/webid/dialog_controller.h"
#include "content/public/browser/webid/identity_request_account.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom-shared.h"
#include "url/gurl.h"

// What moves the Chrome FedCM UI from one screen to the next: the events that
// a `DialogSurface` reduces (`event::*`, `DialogEvent`), the effects that it
// returns for them (`effect::*`, `DialogEffect`, `DialogEffects`), and the
// pure helpers that the reducers of the different surfaces share. Everything
// here is a value type or a function without side effects; the state itself
// is in dialog_state.h.

namespace webid {

namespace event {

// What happened: what the user did on a surface, or which step the request
// moved to. An event that carries data takes all of its fields in its
// constructor: there is no default constructor and no arbitrary default for an
// enum.

// -- Events where surfaces can differ -----------------------------------------

// The accounts to offer are ready. They are in `DialogState::accounts`, and
// `DialogState::screen` is still the screen that was up before them.
struct AccountsArrived {
  friend bool operator==(const AccountsArrived&,
                         const AccountsArrived&) = default;
};

// The user clicked an account row on an account chooser screen.
struct AccountChosen {
  explicit AccountChosen(
      scoped_refptr<content::IdentityRequestAccount> account);
  AccountChosen(const AccountChosen&);
  AccountChosen(AccountChosen&&) noexcept;
  AccountChosen& operator=(const AccountChosen&);
  AccountChosen& operator=(AccountChosen&&);
  ~AccountChosen();

  friend bool operator==(const AccountChosen&, const AccountChosen&) = default;

  // The account clicked by the user.
  scoped_refptr<content::IdentityRequestAccount> account;
};

// The user clicked the back control to return to the full account chooser.
struct BackClicked {
  friend bool operator==(const BackClicked&, const BackClicked&) = default;
};

// The user clicked the "use a different account" control.
struct UseOtherAccountClicked {
  friend bool operator==(const UseOtherAccountClicked&,
                         const UseOtherAccountClicked&) = default;
};

// The user closed the open IdP popup window. Whether that ends the request is
// in `DialogState::popup_close_ends_request`.
struct PopupClosedByUser {
  friend bool operator==(const PopupClosedByUser&,
                         const PopupClosedByUser&) = default;
};

// -- Steps of the request -----------------------------------------------------
//
// The request moved to a step whose screen is built by the surface that
// reduces the event.

// The accounts are being fetched.
struct LoadingStarted {
  LoadingStarted(std::string idp_for_display,
                 blink::mojom::RpContext rp_context);
  LoadingStarted(const LoadingStarted&);
  LoadingStarted(LoadingStarted&&) noexcept;
  LoadingStarted& operator=(const LoadingStarted&);
  LoadingStarted& operator=(LoadingStarted&&);
  ~LoadingStarted();

  friend bool operator==(const LoadingStarted&,
                         const LoadingStarted&) = default;

  // Empty if the request is for more than one IdP.
  std::string idp_for_display;
  // Context string selector (e.g. sign in, sign up, use, continue).
  blink::mojom::RpContext rp_context;
};

// A returning account is being signed in without asking the user.
struct AutoReauthnStarted {
  explicit AutoReauthnStarted(
      scoped_refptr<content::IdentityRequestAccount> account);
  AutoReauthnStarted(const AutoReauthnStarted&);
  AutoReauthnStarted(AutoReauthnStarted&&) noexcept;
  AutoReauthnStarted& operator=(const AutoReauthnStarted&);
  AutoReauthnStarted& operator=(AutoReauthnStarted&&);
  ~AutoReauthnStarted();

  friend bool operator==(const AutoReauthnStarted&,
                         const AutoReauthnStarted&) = default;

  // The returning account being automatically signed in.
  scoped_refptr<content::IdentityRequestAccount> account;
};

// The user has to log in to an IdP before the request can go on.
struct IdpLoginRequired {
  explicit IdpLoginRequired(scoped_refptr<content::IdentityProviderData> idp);
  IdpLoginRequired(const IdpLoginRequired&);
  IdpLoginRequired(IdpLoginRequired&&) noexcept;
  IdpLoginRequired& operator=(const IdpLoginRequired&);
  IdpLoginRequired& operator=(IdpLoginRequired&&);
  ~IdpLoginRequired();

  friend bool operator==(const IdpLoginRequired&,
                         const IdpLoginRequired&) = default;

  // The IdP requiring login (carries `idp_metadata`).
  scoped_refptr<content::IdentityProviderData> idp;
};

// An IdP did not issue a token.
struct ErrorReceived {
  ErrorReceived(scoped_refptr<content::IdentityProviderData> idp,
                std::optional<content::IdentityCredentialTokenError> error);
  ErrorReceived(const ErrorReceived&);
  ErrorReceived(ErrorReceived&&) noexcept;
  ErrorReceived& operator=(const ErrorReceived&);
  ErrorReceived& operator=(ErrorReceived&&);
  ~ErrorReceived();

  friend bool operator==(const ErrorReceived&, const ErrorReceived&) = default;

  // The IdP that failed to issue a token (carries `idp_metadata`).
  scoped_refptr<content::IdentityProviderData> idp;
  // Optional error code and details URL returned by the IdP.
  std::optional<content::IdentityCredentialTokenError> error;
};

// -- Requests from a surface to show the accounts elsewhere -------------------

// The surface showing the accounts asks for them to be shown on a larger
// surface instead (e.g., the omnibox chip expands into the modal dialog).
struct ExpandRequested {
  friend bool operator==(const ExpandRequested&,
                         const ExpandRequested&) = default;
};

// The surface showing the accounts took its UI down without a decision from
// the user (e.g., the ambient bubble when FedCM UI may no longer be shown), so
// the accounts need another surface.
struct SurfaceWithdrawn {
  friend bool operator==(const SurfaceWithdrawn&,
                         const SurfaceWithdrawn&) = default;
};

// -- UI interaction events ----------------------------------------------------

// The user confirmed the account of the `screen::AccountConfirmation` that is
// up (`DialogState::screen`).
struct AccountConfirmed {
  friend bool operator==(const AccountConfirmed&,
                         const AccountConfirmed&) = default;
};

// A non-sheet surface (e.g. omnibox chip) selected `account` directly without
// going through a chooser or confirmation screen. `account` must have no
// fields to disclose.
struct AccountSelectedDirectly {
  explicit AccountSelectedDirectly(
      scoped_refptr<content::IdentityRequestAccount> account);
  AccountSelectedDirectly(const AccountSelectedDirectly&);
  AccountSelectedDirectly(AccountSelectedDirectly&&) noexcept;
  AccountSelectedDirectly& operator=(const AccountSelectedDirectly&);
  AccountSelectedDirectly& operator=(AccountSelectedDirectly&&);
  ~AccountSelectedDirectly();

  friend bool operator==(const AccountSelectedDirectly&,
                         const AccountSelectedDirectly&) = default;

  // The account selected directly from the surface.
  scoped_refptr<content::IdentityRequestAccount> account;
};

// The user chose an IdP to log in to (from an IdP picker, mismatch prompt, or
// login row).
struct IdpChosen {
  explicit IdpChosen(scoped_refptr<content::IdentityProviderData> idp);
  IdpChosen(const IdpChosen&);
  IdpChosen(IdpChosen&&) noexcept;
  IdpChosen& operator=(const IdpChosen&);
  IdpChosen& operator=(IdpChosen&&);
  ~IdpChosen();

  friend bool operator==(const IdpChosen&, const IdpChosen&) = default;

  // The IdP chosen by the user.
  scoped_refptr<content::IdentityProviderData> idp;
};

// The user acknowledged an error screen ("got it" or "more details").
struct ErrorAcknowledged {
  explicit ErrorAcknowledged(bool more_details);

  friend bool operator==(const ErrorAcknowledged&,
                         const ErrorAcknowledged&) = default;

  // True if the user clicked "more details" rather than "got it".
  bool more_details;
};

// The dialog was dismissed without selecting an account.
struct Dismissed {
  explicit Dismissed(content::webid::DialogController::DismissReason reason);

  friend bool operator==(const Dismissed&, const Dismissed&) = default;

  // Why the dialog was dismissed.
  content::webid::DialogController::DismissReason reason;
};

// The user clicked a link (e.g. privacy policy or terms of service) in the UI.
struct LinkClicked {
  LinkClicked(content::webid::DialogController::LinkType link_type, GURL url);
  LinkClicked(const LinkClicked&);
  LinkClicked(LinkClicked&&) noexcept;
  LinkClicked& operator=(const LinkClicked&);
  LinkClicked& operator=(LinkClicked&&);
  ~LinkClicked();

  friend bool operator==(const LinkClicked&, const LinkClicked&) = default;

  // Semantic category of the link (privacy policy, terms of service, etc.).
  content::webid::DialogController::LinkType link_type;
  // Destination URL of the link.
  GURL url;
};

}  // namespace event

// Something that happened to the dialog and that a `DialogSurface` reduces to
// effects: one of the `event::*` structs. Callers may rely on this being a
// `std::variant` and on it being equality comparable. Alternatives may be
// added, and their order may change.
using DialogEvent = std::variant<event::AccountsArrived,
                                 event::AccountChosen,
                                 event::AccountConfirmed,
                                 event::AccountSelectedDirectly,
                                 event::BackClicked,
                                 event::UseOtherAccountClicked,
                                 event::PopupClosedByUser,
                                 event::IdpChosen,
                                 event::ErrorAcknowledged,
                                 event::Dismissed,
                                 event::LinkClicked,
                                 event::ExpandRequested,
                                 event::SurfaceWithdrawn,
                                 event::LoadingStarted,
                                 event::AutoReauthnStarted,
                                 event::IdpLoginRequired,
                                 event::ErrorReceived>;

namespace effect {

// -- Pure composable effect primitives ----------------------------------------
//
// Every effect takes its mandatory fields in its constructor: there is no
// default constructor and no arbitrary default for an enum. An effect with an
// optional flag has a fluent `set_*()` setter.

// Transitions the UI to `screen`, optionally naming a target `surface`.
struct ShowScreen {
  // Shows `screen` on the surface that the event was reduced on.
  explicit ShowScreen(DialogScreen screen);
  // Shows `screen` on `surface`, which may be another surface than the one
  // that the event was reduced on.
  ShowScreen(DialogScreen screen, SurfaceType surface);
  ShowScreen(const ShowScreen&);
  ShowScreen(ShowScreen&&) noexcept;
  ShowScreen& operator=(const ShowScreen&);
  ShowScreen& operator=(ShowScreen&&);
  ~ShowScreen();

  ShowScreen&& set_close_current_surface(bool value) && {
    close_current_surface = value;
    return std::move(*this);
  }

  DialogScreen screen;
  // Where to show `screen`. A reducer that leaves it unset shows the screen
  // on its own surface (`DialogSurface::Reduce()` fills that in).
  std::optional<SurfaceType> surface;
  // Whether switching to a different surface closes the previous one first.
  bool close_current_surface = true;
};

// Re-runs account presentation on `surface` (so `surface` picks its own
// account screen via `AccountsArrived`), preserving `close_current_surface`.
struct ReopenAccountsOn {
  explicit ReopenAccountsOn(SurfaceType surface);

  ReopenAccountsOn&& set_close_current_surface(bool value) && {
    close_current_surface = value;
    return std::move(*this);
  }

  // Target surface to present the accounts on.
  SurfaceType surface;
  // Whether switching to `surface` closes the previous surface first.
  bool close_current_surface = true;
};

// Reports an account selection to the protocol delegate. The controller
// derives `is_sign_in` via `IsIdpClaimedElseBrowserSignIn()`.
struct SelectAccount {
  explicit SelectAccount(
      scoped_refptr<content::IdentityRequestAccount> account);
  SelectAccount(const SelectAccount&);
  SelectAccount(SelectAccount&&) noexcept;
  SelectAccount& operator=(const SelectAccount&);
  SelectAccount& operator=(SelectAccount&&);
  ~SelectAccount();

  // The selected account.
  scoped_refptr<content::IdentityRequestAccount> account;
};

// Asks the protocol delegate to open the IdP login flow for `idp`.
struct LoginToIdP {
  LoginToIdP(scoped_refptr<content::IdentityProviderData> idp,
             bool can_append_hints);
  LoginToIdP(const LoginToIdP&);
  LoginToIdP(LoginToIdP&&) noexcept;
  LoginToIdP& operator=(const LoginToIdP&);
  LoginToIdP& operator=(LoginToIdP&&);
  ~LoginToIdP();

  // The IdP to log in to.
  scoped_refptr<content::IdentityProviderData> idp;
  // Whether login/domain hints may be appended to the IdP login URL.
  bool can_append_hints;
};

// Notifies the protocol delegate that the user acknowledged the error dialog.
struct AcknowledgeError {
  explicit AcknowledgeError(bool more_details);

  // True if the user clicked "more details" rather than "got it".
  bool more_details;
};

// Opens a link clicked by the user (e.g., privacy policy or terms of service).
struct OpenUrl {
  OpenUrl(content::webid::DialogController::LinkType link_type, GURL url);
  OpenUrl(const OpenUrl&);
  OpenUrl(OpenUrl&&) noexcept;
  OpenUrl& operator=(const OpenUrl&);
  OpenUrl& operator=(OpenUrl&&);
  ~OpenUrl();

  // Semantic category of the link (privacy policy, terms of service, etc.).
  content::webid::DialogController::LinkType link_type;
  // Destination URL to open.
  GURL url;
};

// Dismisses the active request with `reason`.
struct Dismiss {
  explicit Dismiss(content::webid::DialogController::DismissReason reason);

  // Why the request is dismissed.
  content::webid::DialogController::DismissReason reason;
};

}  // namespace effect

// One thing to do in response to a `DialogEvent`: one of the `effect::*`
// structs. Callers may rely on this being a `std::variant`. Alternatives may
// be added, and their order may change.
using DialogEffect = std::variant<effect::ShowScreen,
                                  effect::ReopenAccountsOn,
                                  effect::SelectAccount,
                                  effect::LoginToIdP,
                                  effect::AcknowledgeError,
                                  effect::OpenUrl,
                                  effect::Dismiss>;
// What to do in response to a `DialogEvent`, in the order in which to do it.
// Empty if the event changes nothing. Callers may rely on this being a
// `std::vector`.
using DialogEffects = std::vector<DialogEffect>;

namespace screen {

// -- Pure screen helpers shared across surface reducers -----------------------

// Returns whether an active mode surface (Desktop modal, Android active sheet)
// can show the account chooser of a request for `idp_count` IdPs: there is one
// IdP, or several and `kFedCmActiveModeMultipleIdentityProviders` is enabled.
bool CanActiveSurfaceShowAccountChooser(size_t idp_count);
// Returns whether `account`, chosen on a passive mode surface, is confirmed on
// an active mode surface instead: `kFedCmIdpLinks` is enabled, `account` has
// fields to disclose, and the active mode surface can show the account chooser
// for the IdPs of `state`.
bool ShouldConfirmPassiveAccountOnActive(
    const DialogState& state,
    const content::IdentityRequestAccount& account);

}  // namespace screen

// -- Pure helpers shared across surface reducers ------------------------------

// Returns whether `idp` has a login status mismatch or a filtered-out account.
// Active mode surfaces also offer a login control when
// `idp_metadata.supports_add_account` is set; this does not cover that case.
bool NeedsLoginControl(const content::IdentityProviderData& idp);
// Returns whether the confirmation of `account` shows the links of its IdP:
// `kFedCmIdpLinks` is enabled, `account` has fields to disclose, and the IdP
// has at least one link (account management, privacy policy, terms of
// service). `account.identity_provider` must be set.
bool ShouldShowIdpLinks(const content::IdentityRequestAccount& account);
// Returns whether the active mode confirmation UI wraps the disclosure text
// and the IdP links in a container panel: `kFedCmPermissionUiWithContainer` or
// `kFedCmIdpLinks` is enabled.
bool ShouldUsePermissionContainerUi();
// Returns whether `account` has signed in to the site before: what the IdP
// claims (`idp_claimed_login_state`) if it claims anything, otherwise what the
// browser knows (`browser_trusted_login_state`).
bool IsIdpClaimedElseBrowserSignIn(
    const content::IdentityRequestAccount& account);
// Returns the accounts, out of `accounts` and in the same order, that were
// newly logged in to during the request (`DisplayPriority::kNew`).
std::vector<scoped_refptr<content::IdentityRequestAccount>> NewAccountsOf(
    const std::vector<scoped_refptr<content::IdentityRequestAccount>>&
        accounts);
// Returns the number of accounts of `state` plus the number of its IdPs with a
// login status mismatch.
size_t CountAccountsOrMismatches(const DialogState& state);
// Returns the effects that show `state.screen` again if it is an account
// selection screen, and the effect that ends the request otherwise. This is
// what the Android sheets do when the user closes the IdP login pop-up: they
// judge by the screen that is up as the pop-up closes.
DialogEffects ReshowAccountSelectionOrDismiss(const DialogState& state);

}  // namespace webid

#endif  // CHROME_BROWSER_UI_WEBID_DIALOG_TRANSITION_H_
