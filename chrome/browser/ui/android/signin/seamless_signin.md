# Seamless sign-in on Android

Seamless sign-in lets a signed-out user sign in to Chrome in one tap with a
specified on-device account. Instead of opening the sign-in bottom sheet,
starting a seamless flow signs in directly with the selected account in the flow
configuration, then shows a confirmation snackbar with an Undo action. A bottom
sheet (or modal dialog on tablets) can still appear when user confirmation or
recovery is needed, such as for managed accounts or sign-in errors.

Only use seamless sign-in on entry points that show enough context up front.
Otherwise use `DEFAULT_ACCOUNT_BOTTOM_SHEET` or `CHOOSE_ACCOUNT_BOTTOM_SHEET`
(for example, compact surfaces like the signed-out NTP identity disc or web
sign-in).

For exact flow behavior, see
[`BottomSheetSigninAndHistorySyncCoordinator`](java/src/org/chromium/chrome/browser/ui/signin/BottomSheetSigninAndHistorySyncCoordinator.java)
and
[`SeamlessSigninCoordinator`](java/src/org/chromium/chrome/browser/ui/signin/account_picker/SeamlessSigninCoordinator.java).

## Eligibility and requirements

**All new sign-in promos must be seamless by default.** New seamless sign-in
entry points still require Chrome Privacy, UX, and Sign-in `OWNERS`
(`//components/signin/ANDROID_OWNERS`) approval.

Requirements:

* **Clear sign-in intent:** The title and/or primary button must clearly state
  that the user is signing in to Chrome.
* **Visible account email:** Show the exact email address of the account that
  will be signed in, made clearly distinguishable (for example, paired with its
  avatar).
* **Undo snackbar:** A post-sign-in confirmation snackbar with an Undo action is
  shown when enabled correctly via the flow configuration
  (`useSeamlessWithAccountSignin`).

Other considerations for callers:

* The seamless flow is only valid for a given on-device account and aborts when
  there are 0 accounts on the device (or the account is missing). Handle the
  0-account case separately if it is a valid scenario.
* Consider providing a way in the caller's UI for the user to select another
  account instead of the default one (for example, via `CHOOSE_ACCOUNT_BOTTOM_SHEET`
  with `shouldShowSigninSnackbar(true)`).

## How to integrate

### For a new sign-in promo

Reuse
[`SigninPromoCoordinator`](java/src/org/chromium/chrome/browser/ui/signin/signin_promo/SigninPromoCoordinator.java)
and
[`SigninPromoDelegate`](java/src/org/chromium/chrome/browser/ui/signin/signin_promo/SigninPromoDelegate.java),
which already provide the layout, account display, account switcher, loading
state, 0-account fallback, and Undo dismissal. Subclass `SigninPromoDelegate`
under `signin_promo/` (`isSeamlessSigninAllowed()` defaults to `true`;
overriding it to `false`, as in `HistoryPageSigninPromoDelegate`, is an
exception and should be avoided) and register the layout in
`SigninPromoCoordinator.getLayoutResId()` if using `buildPromoView()`.

### For a non-sign-in-promo entry point with custom UI

If seamless sign-in should be triggered for a non-sign-in-promo entry point with
custom UI, create the coordinator via
[`SigninAndHistorySyncActivityLauncher.createBottomSheetSigninCoordinatorAndObserveAddAccountResult`](java/src/org/chromium/chrome/browser/ui/signin/SigninAndHistorySyncActivityLauncher.java)
early in the host lifecycle (and call `destroy()` on teardown), then enable
seamless mode using
[`BottomSheetSigninAndHistorySyncConfig.Builder#useSeamlessWithAccountSignin`](java/src/org/chromium/chrome/browser/ui/signin/BottomSheetSigninAndHistorySyncConfig.java),
passing the exact `CoreAccountId` displayed in the UI.

See `SigninPromoCoordinator` and `SigninPromoDelegate` for a complete wiring
example (including the companion `CHOOSE_ACCOUNT_BOTTOM_SHEET` flow).
