// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBID_DIALOG_STATE_H_
#define CHROME_BROWSER_UI_WEBID_DIALOG_STATE_H_

#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "content/public/browser/webid/dialog_controller.h"
#include "content/public/browser/webid/identity_request_account.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom-shared.h"

// The state of the Chrome FedCM UI for one request: the places where a dialog
// can be shown (`SurfaceType`), the screens that it can show (`screen::*`,
// `DialogScreen`), and what is true for the whole request (`DialogState`).
// What moves the state from one screen to the next (events and effects) is in
// dialog_transition.h.

namespace webid {

// The places where a dialog can be shown. Each `DialogSurface` reports its own
// (`DialogSurface::GetType()`).
enum class SurfaceType {
  // Nothing was placed yet.
  kNone,
  // Desktop.
  kBubble,
  kModal,
  kChip,
  kAmbientBubble,
  // Android.
  kPassiveSheet,
  kActiveSheet,
};

// What came of showing a screen on a surface.
enum class [[nodiscard]] ShowResult {
  // The screen is on the surface.
  kShown,
  // Nothing new had to be shown and nothing is wrong (e.g., active mode auto
  // re-authn keeps the loading dialog that is already up).
  kNotNeeded,
  // This surface cannot take the screen right now (e.g., the permission prompt
  // system turned the ambient bubble down). Another surface may.
  kDeclined,
  // The screen could not be shown at all.
  kFailed,
};

namespace screen {

// The screens of the Chrome FedCM UI. Each one carries the data that is only
// meaningful while it is up; what is true for the whole request is in
// `DialogState`.
//
// A screen also says which controls it exposes, wherever that depends on the
// accounts or surface policy: `DialogSurface::Reduce()` decides it,
// `ChromeDialogController` validates and stores it, and the view draws what the
// screen says rather than working it out from raw accounts and IdPs.
//
// Every screen takes its mandatory fields in its constructor: there is no
// default constructor and no arbitrary default for an enum. A screen with
// optional fields has fluent `set_*()` setters, so that it can be built in one
// expression:
//   screen::AccountConfirmation(account)
//       .set_can_go_back(true)
//       .set_has_disclosure_text(true)

// Shown in active mode while the accounts are fetched.
struct Loading {
  Loading(std::string idp_for_display, blink::mojom::RpContext rp_context);
  Loading(const Loading&);
  Loading(Loading&&) noexcept;
  Loading& operator=(const Loading&);
  Loading& operator=(Loading&&);
  ~Loading();

  friend bool operator==(const Loading&, const Loading&) = default;

  // Empty if the request is for more than one IdP.
  std::string idp_for_display;
  // Context string selector (e.g. sign in, sign up, use, continue).
  blink::mojom::RpContext rp_context;
};

// The list of accounts to choose from.
struct AccountChooser {
  explicit AccountChooser(
      std::vector<scoped_refptr<content::IdentityRequestAccount>> accounts);
  AccountChooser(const AccountChooser&);
  AccountChooser(AccountChooser&&) noexcept;
  AccountChooser& operator=(const AccountChooser&);
  AccountChooser& operator=(AccountChooser&&);
  ~AccountChooser();

  AccountChooser&& set_idp(
      scoped_refptr<content::IdentityProviderData> value) && {
    idp = std::move(value);
    return std::move(*this);
  }
  AccountChooser&& set_can_go_back(bool value) && {
    can_go_back = value;
    return std::move(*this);
  }
  AccountChooser&& set_returning_accounts(
      std::vector<scoped_refptr<content::IdentityRequestAccount>> value) && {
    returning_accounts = std::move(value);
    return std::move(*this);
  }
  AccountChooser&& set_login_idps(
      std::vector<scoped_refptr<content::IdentityProviderData>> value) && {
    login_idps = std::move(value);
    return std::move(*this);
  }
  AccountChooser&& set_offers_other_account(bool value) && {
    offers_other_account = value;
    return std::move(*this);
  }
  AccountChooser&& set_has_continue_button(bool value) && {
    has_continue_button = value;
    return std::move(*this);
  }
  AccountChooser&& set_rows_are_static(bool value) && {
    rows_are_static = value;
    return std::move(*this);
  }

  // The rows, in display order. The row of an account that is filtered out
  // (`IdentityRequestAccount::is_filtered_out`) is disabled: it cannot be
  // chosen.
  std::vector<scoped_refptr<content::IdentityRequestAccount>> accounts;

  // The IdP that the chooser is for, if its rows and its controls are all of
  // one IdP. Null if the chooser is for several IdPs.
  scoped_refptr<content::IdentityProviderData> idp;

  // Whether the screen has a way back, which leads to the account chooser
  // with all the accounts that there are to choose from.
  bool can_go_back = false;

  // The accounts, out of `accounts`, whose rows carry the "you used this on
  // this site" marker.
  std::vector<scoped_refptr<content::IdentityRequestAccount>>
      returning_accounts;

  // The IdPs that have a login row after the accounts (`event::IdpChosen`) on a
  // surface without an IdP picker.
  std::vector<scoped_refptr<content::IdentityProviderData>> login_idps;

  // Whether the screen has the "use a different account" control
  // (`event::UseOtherAccountClicked`).
  bool offers_other_account = false;

  // Whether the screen has a continue button that chooses the only account.
  bool has_continue_button = false;

  // Whether the rows only show the accounts, rather than being controls that
  // choose them. Only with `has_continue_button`.
  bool rows_are_static = false;
};

// One account to confirm, with a continue button.
struct AccountConfirmation {
  explicit AccountConfirmation(
      scoped_refptr<content::IdentityRequestAccount> account);
  AccountConfirmation(const AccountConfirmation&);
  AccountConfirmation(AccountConfirmation&&) noexcept;
  AccountConfirmation& operator=(const AccountConfirmation&);
  AccountConfirmation& operator=(AccountConfirmation&&);
  ~AccountConfirmation();

  AccountConfirmation&& set_can_go_back(bool value) && {
    can_go_back = value;
    return std::move(*this);
  }
  AccountConfirmation&& set_has_disclosure_text(bool value) && {
    has_disclosure_text = value;
    return std::move(*this);
  }
  AccountConfirmation&& set_has_idp_links(bool value) && {
    has_idp_links = value;
    return std::move(*this);
  }
  AccountConfirmation&& set_account_row_confirms(bool value) && {
    account_row_confirms = value;
    return std::move(*this);
  }
  AccountConfirmation&& set_use_container_ui(bool value) && {
    use_container_ui = value;
    return std::move(*this);
  }

  // The account being confirmed.
  scoped_refptr<content::IdentityRequestAccount> account;
  // Whether the screen has a way back to the full account chooser.
  bool can_go_back = false;

  // Whether the screen shows disclosure text (RP privacy policy / ToS):
  // `account` has fields to disclose.
  bool has_disclosure_text = false;

  // Whether the screen shows the IdP links below the disclosure text.
  bool has_idp_links = false;

  // Whether clicking the account row itself confirms the account.
  bool account_row_confirms = false;

  // Whether disclosure text and IdP links are styled inside a container panel
  // (e.g., `kFedCmPermissionUiWithContainer` or `kFedCmIdpLinks`).
  bool use_container_ui = false;
};

// The list of IdPs to log in to: one row per IdP of `DialogState::idps`.
struct IdpPicker {
  explicit IdpPicker(bool can_go_back);

  // Whether the screen has a way back to the account chooser.
  bool can_go_back;
};

// Shown after `account` was selected, while the token is fetched.
struct Verifying {
  enum class SelectedBy {
    // The user, via a control of the screen (`event::AccountChosen`,
    // `event::AccountConfirmed`).
    kUserOnScreen,
    // The view directly (`event::AccountSelectedDirectly`, e.g. omnibox chip).
    kView,
    // The browser automatically when accounts arrive (e.g., returning account
    // after IdP login popup).
    kBrowser,
  };

  Verifying(scoped_refptr<content::IdentityRequestAccount> account,
            SelectedBy selected_by);
  Verifying(const Verifying&);
  Verifying(Verifying&&) noexcept;
  Verifying& operator=(const Verifying&);
  Verifying& operator=(Verifying&&);
  ~Verifying();

  Verifying&& set_shown_over(std::optional<AccountChooser> value) && {
    shown_over = std::move(value);
    return std::move(*this);
  }

  // The account whose token is being fetched.
  scoped_refptr<content::IdentityRequestAccount> account;

  // How `account` was selected.
  SelectedBy selected_by;

  // Optional account chooser that the verifying state is shown over (used by
  // the desktop modal when the browser auto-selects while the IdP picker was
  // up).
  std::optional<AccountChooser> shown_over;
};

// Shown while the token is fetched for `account` (auto re-authentication).
struct AutoReauthn {
  explicit AutoReauthn(scoped_refptr<content::IdentityRequestAccount> account);
  AutoReauthn(const AutoReauthn&);
  AutoReauthn(AutoReauthn&&) noexcept;
  AutoReauthn& operator=(const AutoReauthn&);
  AutoReauthn& operator=(AutoReauthn&&);
  ~AutoReauthn();

  // The returning account being automatically signed in.
  scoped_refptr<content::IdentityRequestAccount> account;
};

// Asks the user whether to log in to `idp` (mismatch / failure dialog).
struct IdpLoginPrompt {
  explicit IdpLoginPrompt(scoped_refptr<content::IdentityProviderData> idp);
  IdpLoginPrompt(const IdpLoginPrompt&);
  IdpLoginPrompt(IdpLoginPrompt&&) noexcept;
  IdpLoginPrompt& operator=(const IdpLoginPrompt&);
  IdpLoginPrompt& operator=(IdpLoginPrompt&&);
  ~IdpLoginPrompt();

  // The IdP requiring login (carries `idp_metadata`).
  scoped_refptr<content::IdentityProviderData> idp;
};

// Tells the user that `idp` did not issue a token. It has a "got it" button.
struct Error {
  Error(scoped_refptr<content::IdentityProviderData> idp,
        std::optional<content::IdentityCredentialTokenError> error);
  Error(const Error&);
  Error(Error&&) noexcept;
  Error& operator=(const Error&);
  Error& operator=(Error&&);
  ~Error();

  // Whether the screen has the "more details" control: `error` has a URL.
  bool has_more_details_button() const {
    return error.has_value() && !error->url.is_empty();
  }

  // The IdP that failed to issue a token (carries `idp_metadata`).
  scoped_refptr<content::IdentityProviderData> idp;
  // Optional error code and details URL returned by the IdP.
  std::optional<content::IdentityCredentialTokenError> error;
};

}  // namespace screen

// The screen that a dialog shows: one of the `screen::*` structs, or
// `std::monostate` if no screen has been shown yet. Callers may rely on this
// being a `std::variant` (`std::visit`, `std::get_if`, ...). Alternatives may
// be added, and their order may change.
using DialogScreen = std::variant<std::monostate,
                                  screen::Loading,
                                  screen::AccountChooser,
                                  screen::AccountConfirmation,
                                  screen::IdpPicker,
                                  screen::Verifying,
                                  screen::AutoReauthn,
                                  screen::IdpLoginPrompt,
                                  screen::Error>;

// Canonical Chrome UI state for one FedCM request. Owned and written
// exclusively by `ChromeDialogController` and read by platform coordinators,
// `DialogSurface`s, and views.
struct DialogState {
  DialogState();
  DialogState(const DialogState&);
  DialogState(DialogState&&) noexcept;
  DialogState& operator=(const DialogState&);
  DialogState& operator=(DialogState&&);
  ~DialogState();

  // Mode of the active FedCM request (passive or active).
  blink::mojom::RpMode rp_mode = blink::mojom::RpMode::kPassive;
  // Relying party display strings and decoded favicon (`rp_icon`).
  content::RelyingPartyData rp_data;

  // Identity providers participating in the request.
  std::vector<scoped_refptr<content::IdentityProviderData>> idps;
  // Accounts available for selection.
  std::vector<scoped_refptr<content::IdentityRequestAccount>> accounts;

  // What is currently on screen, and the surface it is on. `surface` is
  // `kNone` until the first screen is placed.
  DialogScreen screen;
  SurfaceType surface = SurfaceType::kNone;

  // The surface where the UI of the request first appeared. Unlike `surface`,
  // it stays put when a later screen moves elsewhere (e.g., from the ambient
  // bubble to the modal dialog). Cleared if that surface takes its UI down
  // before the user acts on it.
  SurfaceType initial_surface = SurfaceType::kNone;

  // The IdP window currently open on top of `screen`, if any.
  std::optional<content::webid::IdpPopup> open_popup;

  // Whether closing the currently open pop-up ends the request (judged when
  // the pop-up opens on Desktop; Android judges at close time).
  bool popup_close_ends_request = false;
};

namespace screen {

// Returns whether `screen` is one on which the user selects an account or an
// IdP (account chooser, account confirmation, or IdP picker).
bool IsAccountSelection(const DialogScreen& screen);
// Returns whether `screen` only reports the progress of a sign-in that is
// already under way (verifying, auto re-authn), so the request goes on without
// it.
bool IsSignInProgress(const DialogScreen& screen);
// Returns whether `screen` is one from which the user signs in to an IdP
// (loading, login prompt, account chooser, or IdP picker).
bool IsIdpSigninScreen(const DialogScreen& screen);

}  // namespace screen

}  // namespace webid

#endif  // CHROME_BROWSER_UI_WEBID_DIALOG_STATE_H_
