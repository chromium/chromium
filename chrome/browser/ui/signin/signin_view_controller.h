// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SIGNIN_SIGNIN_VIEW_CONTROLLER_H_
#define CHROME_BROWSER_UI_SIGNIN_SIGNIN_VIEW_CONTROLLER_H_

#include <memory>
#include <string>

#include "base/functional/callback.h"
#include "base/functional/callback_forward.h"
#include "base/functional/callback_helpers.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "build/build_config.h"
#include "chrome/browser/ui/signin/signin_modal_dialog.h"
#include "chrome/browser/ui/webui/signin/history_sync_optin_helper.h"
#include "chrome/browser/ui/webui/signin/signin_url_utils.h"
#include "chrome/browser/ui/webui/signin/signin_utils.h"
#include "chrome/common/url_constants.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/sync/base/data_type.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/cross_device_signin_promo_manager.h"
#include "chrome/browser/signin/web_signin_interceptor.h"
#include "chrome/browser/ui/profiles/signin_intercept_first_run_experience_options.h"
#include "chrome/browser/ui/webui/signin/signin_email_confirmation_dialog.h"
#include "components/signin/public/identity_manager/account_info.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#error This file should only be included on desktop.
#endif

class AccountInfo;
class BrowserWindowInterface;
class CrossDeviceSigninQrBubbleAnchor;
class Profile;
class SigninUIError;
class TabStripModel;
struct CoreAccountId;
struct CoreAccountInfo;

namespace content {
class WebContents;
}

namespace signin_metrics {
enum class AccessPoint;
enum class PromoAction;
enum class Reason;
enum class SourceForRefreshTokenOperation;
}  // namespace signin_metrics

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
class DiceWebSigninInterceptionBubbleView;
struct AccountSwitchingBubbleData;
namespace signin {
enum class AccountSwitchingPromoResult;
}  // namespace signin
namespace {
class NewTabWebContentsObserver;
}
#endif

// Class responsible for showing and hiding all sign-in related UIs
// (modal sign-in, DICE full-tab sign-in page, sync confirmation dialog, sign-in
// error dialog, reauth prompt). Sync confirmation is used on
// Win/Mac/Linux/Chrome OS. Sign-in is only used on Win/Mac/Linux because
// Chrome OS has its own sign-in flow and doesn't use DICE.
class SigninViewController {
 public:
  DECLARE_USER_DATA(SigninViewController);

  // Returns the controller for `browser`, or null if it does not have one.
  static SigninViewController* From(BrowserWindowInterface* browser);

  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(
      kSignoutConfirmationDialogViewElementId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kHistorySyncOptinViewId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kSigninErrorViewId);

  class Observer : public base::CheckedObserver {
   public:
    // Called when a sigin-in modal dialog is closed.
    virtual void OnModalSigninDialogClosed() {}

   protected:
    ~Observer() override = default;
  };

  // Add/Remove an `observer`; cannot be NULL.
  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  SigninViewController(BrowserWindowInterface* browser,
                       Profile* profile,
                       TabStripModel* tab_strip_model);

  SigninViewController(const SigninViewController&) = delete;
  SigninViewController& operator=(const SigninViewController&) = delete;

  virtual ~SigninViewController();

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Returns true if Chrome new tab page/blank is displayed in `contents`.
  static bool IsNTPTab(content::WebContents* contents);

  // Returns true if a tabbed browser of `profile` has a Chrome signin tab that
  // can be reused for an extension request, i.e. a tab for the signin page
  // that `ShowEnableHistorySyncTab()` (if `enable_history_sync` is true) or
  // `ShowDiceAddAccountTab()` would open for `email_hint`. The signin URL does
  // not depend on the access point, so tabs opened from other access points
  // match too. Extensions do not activate an existing signin tab, so there is
  // nothing to show for the request in this case.
  static bool HasDiceSigninTabForExtensions(Profile* profile,
                                            bool enable_history_sync,
                                            const std::string& email_hint);

  // Shows a Chrome signin tab that offers history sync after signin when
  // appropriate for `access_point`. `email_hint` may be empty.
  // Note: If the user has already set a syncing primary account, then this is
  // considered a reauth of the primary account, and `email_hint` is ignored.
  void ShowEnableHistorySyncTab(signin_metrics::AccessPoint access_point,
                                signin_metrics::PromoAction promo_action,
                                const std::string& email_hint);

  // Shows the Dice "add account" tab, which adds an account to the browser but
  // does not turn sync on. |email_hint| may be empty.
  virtual void ShowDiceAddAccountTab(signin_metrics::AccessPoint access_point,
                                     const std::string& email_hint);

  // Opens the Gaia logout page in a new tab. This removes the accounts from the
  // web, as well as from Chrome (Dice intercepts the web signout and
  // invalidates all Chrome accounts). If a primary account is set, this
  // function does not clear it, but still invalidates its credentials.
  // This is the only way to properly signout all accounts. In particular,
  // calling Gaia logout programmatically or revoking the tokens does not sign
  // out SAML accounts completely (see https://crbug.com/40125905).
  void ShowGaiaLogoutTab(signin_metrics::SourceForRefreshTokenOperation source);

  // Shows the modal signin intercept first run experience dialog as a
  // browser-modal dialog on top of the `browser_`'s window. `account_id`
  // corresponds to the intercepted or newly signed-in account. If non-null,
  // `on_close_callback` is posted asynchronously to the current task runner
  // once the dialog closes (including on abort, replacement, or teardown).
  void ShowModalInterceptFirstRunExperienceDialog(
      const CoreAccountId& account_id,
      signin_metrics::AccessPoint access_point,
      const SigninInterceptFirstRunExperienceOptions& options = {},
      base::OnceClosure on_close_callback = base::OnceClosure());

  // Possibly show a confirmation prompt and then sign the user out, open a
  // reauth tab, or do nothing depending on the user choice.
  void SignoutOrReauthWithPrompt(
      signin_metrics::AccessPoint reauth_access_point,
      signin_metrics::ProfileSignout profile_signout_source,
      signin_metrics::SourceForRefreshTokenOperation token_signout_source);

  // Called by extensions to ask the user to sign in to chrome while they are
  // signed in on the web only.
  // This opens/reuses a new tab page and opens a modal dialog.
  // Note: This should  only be called if the dialog is not already showing.
  void MaybeShowChromeSigninDialogForExtensions(
      const std::u16string& extension_name_for_display,
      base::OnceClosure on_complete);

  // Shows the modal profile customization dialog as a browser-modal dialog on
  // top of the |browser_|'s window. `style` selects the version of the page.
  void ShowModalProfileCustomizationDialog(ProfileCustomizationStyle style);

  // Shows the modal sign-in email confirmation dialog as a tab-modal dialog on
  // top of the currently displayed WebContents in |browser_|.
  void ShowModalSigninEmailConfirmationDialog(
      const std::string& last_email,
      const std::string& email,
      SigninEmailConfirmationDialog::Callback callback);

  // Shows the cross-device sign-in QR code bubble. Post-save entry points
  // anchor to the corresponding omnibox page action; other entry points anchor
  // to the AvatarButton if available, or float centered on the browser window
  // otherwise (e.g. in popup windows without a toolbar). `closing_callback`
  // runs when the bubble closes for any reason (including failing to show).
  // `explicit_dismissal_callback` runs only if the user explicitly dismisses
  // the bubble (close button or Escape key).
  void ShowCrossDeviceSigninQrBubble(
      GURL qr_code_url,
      base::OnceClosure closing_callback,
      CrossDeviceSigninPromoEntryPoint entry_point,
      base::OnceClosure explicit_dismissal_callback = base::NullCallback());

  // Shows the Smart Account Switching prompt bubble offering to switch from
  // `bubble_data.primary_account` to `bubble_data.target_account`, anchored to
  // the profile avatar button. Invokes `callback` once with the outcome
  // (including `kNotDisplayedNoAvatarButton` if no visible avatar button is
  // available, or `kNotDisplayedOther` if aborted before display). Returns a
  // scoped handle that closes or cancels this bubble session when run or
  // destroyed.
  [[nodiscard]] base::ScopedClosureRunner ShowAccountSwitchingBubble(
      const AccountSwitchingBubbleData& bubble_data,
      base::OnceCallback<void(signin::AccountSwitchingPromoResult)> callback);

  // Shows the Smart Account Switching post-switch confirmation bubble anchored
  // to the profile avatar button for the profile's current primary account.
  // `previous_account` is the account switched from (used by the bubble to
  // render arm-specific illustration details when applicable). Does nothing if
  // no eligible primary account or visible avatar button is available.
  void ShowAccountSwitchingConfirmationBubble(
      const AccountInfo& previous_account);

  // Shows the Smart Account Switching browser-modal confirmation dialog before
  // switching the profile's primary account back to `target_account`. Invokes
  // `on_confirm` only when the user accepts the dialog. Does nothing if the
  // browser window, primary account, or `target_account` is not eligible.
  void ShowAccountSwitchingSwitchBackConfirmationDialog(
      const CoreAccountInfo& target_account,
      base::OnceClosure on_confirm);

  // Shows the Dice web sign-in interception bubble and returns a handle that
  // closes the bubble when destroyed. Replaces any existing interception
  // bubble currently shown by this controller.
  std::unique_ptr<ScopedWebSigninInterceptionBubbleHandle>
  ShowSigninInterceptionBubble(
      const WebSigninInterceptor::Delegate::BubbleParameters& bubble_parameters,
      base::OnceCallback<void(SigninInterceptionResult)> callback);

  // Shows the Chrome Signin bubble
  // (`SigninInterceptionType::kChromeSigninNonIntercept`) for `account`. The
  // bubble is owned by `SigninViewController`; if accepted, it signs the user
  // into Chrome using `access_point` and closes the bubble.
  void ShowChromeSigninBubble(const AccountInfo& account,
                              signin_metrics::AccessPoint access_point);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  // Shows the modal history sync opt in dialog as a browser-modal dialog on top
  // of the `browser_`'s window. Executes the provided callback when the dialog
  // closes.
  void ShowModalHistorySyncOptInDialog(
      bool should_close_modal_dialog,
      HistorySyncOptinHelper::FlowCompletedCallback
          history_optin_completed_callback);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

  // Shows the modal managed user notice dialog as a browser-modal dialog on
  // top of the `browser_`'s window. `domain_name` is the domain of the
  // enterprise account being shown. `callback` is called with the user's action
  // on the dialog.
  // If `profile_creation_required_by_policy` is true, the wording of the dialog
  // will tell the user that an admin requires a new profile for the account,
  // otherwise the default wording will be used.
  // When `show_link_data_option` is false, the callback is called with either
  // SIGNIN_CHOICE_CANCEL or SIGNIN_CHOICE_NEW_PROFILE.
  // `process_user_choice_callback` is the callback that handles the user
  // choice. This callback may contain a callback to notify UI that that the
  // operation is done. If no UI notification is required, that callback does
  // not need to be set.
  // `done_callback` is the callback when the flow is complete, this is
  // where The UI cleanups should be handled.
  void ShowModalManagedUserNoticeDialog(
      std::unique_ptr<signin::EnterpriseProfileCreationDialogParams>
          create_param);

#if !BUILDFLAG(IS_CHROMEOS)
  // If `error.message()` is not empty, shows the modal sign-in error dialog as
  // a browser-modal dialog on top of the `browser_`'s window.
  void ShowModalSigninErrorDialog(const SigninUIError& error);
#endif

  // Returns true if the modal dialog is shown.
  bool ShowsModalDialog() const;

  // Returns true if a bubble-based signin flow (e.g., interception bubble,
  // Chrome Signin bubble, cross-device QR bubble, or Smart Account Switching
  // bubble) is currently shown or pending display.
  bool ShowsOrHasPendingBubble() const;

  // Returns true if any signin modal dialog or bubble is currently shown or
  // pending display.
  bool HasActiveOrPendingSigninUi() const;

  // Closes the tab-modal signin flow previously shown using this
  // SigninViewController, if one exists. Does nothing otherwise.
  void CloseModalSignin();

  // Closes the bubble-based signin flow previously shown using this
  // SigninViewController, if one exists. Does nothing otherwise.
  void CloseBubbleSignin();

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Closes any cross-device sign-in QR code bubble (or pending avatar anchor
  // resolution) owned by this controller and synchronously flushes any deferred
  // omnibox anchor cleanup from a `kLostFocus` close, without affecting
  // unrelated sign-in bubbles.
  void CloseCrossDeviceSigninQrBubble();

  // Returns whether a cross-device sign-in QR code bubble is currently visible
  // in this browser window and hovered by the mouse.
  bool IsCrossDeviceSigninQrBubbleHovered() const;
#endif

  // Returns whether `widget` is the currently open sign-in bubble widget.
  bool IsShowingBubbleWidget(const views::Widget* widget) const;

  // Sets the height of the modal signin dialog.
  void SetModalSigninHeight(int height);

  // Called by a `dialog_`' when it closes.
  void OnModalDialogClosed();

  // Called when `bubble_widget_` is closed. Defers C++ object destruction
  // to prevent re-entrancy crashes during the native Views teardown.
  void OnBubbleClosed(views::Widget::ClosedReason reason);

  base::WeakPtr<SigninViewController> AsWeakPtr();

  void TearDownPreBrowserWindowDestruction();

  // Returns the web contents of the modal dialog.
  content::WebContents* GetModalDialogWebContentsForTesting();

  // Returns the currently displayed modal dialog, or nullptr if no modal dialog
  // is currently displayed.
  SigninModalDialog* GetModalDialogForTesting();

 private:
  ui::ScopedUnownedUserData<SigninViewController> scoped_unowned_user_data_;

  friend class ChromeSignoutConfirmationPromptPixelTest;

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Shows the DICE-specific sign-in flow: reuses an existing matching sign-in
  // tab or NTP in `browser_`, or opens a new tab (which `Navigate()` may
  // redirect to another tabbed browser if `browser_` cannot host tabs). Does
  // not attach sign-in tracking or record metrics if the navigation does not
  // start or is cancelled synchronously. `email_hint` may be empty.
  // If `redirect_url` is empty, the Google search URL is used as continue_url.
  // Internal URLs such as the NTP are only supported when `signin_reason` is
  // `signin_metrics::Reason::kSigninPrimaryAccount`.
  void ShowDiceSigninTab(signin_metrics::Reason signin_reason,
                         signin_metrics::AccessPoint access_point,
                         signin_metrics::PromoAction promo_action,
                         const std::string& email_hint,
                         const GURL& redirect_url);

  // Called by `SignoutOrReauthWithPrompt()` once the unsynced datatypes are
  // fetched.
  void SignoutOrReauthWithPromptWithUnsyncedDataTypes(
      signin_metrics::AccessPoint reauth_access_point,
      signin_metrics::ProfileSignout profile_signout_source,
      signin_metrics::SourceForRefreshTokenOperation token_signout_source,
      absl::flat_hash_map<syncer::DataType, size_t> unsynced_datatypes);

  void ShowChromeSigninDialogForExtensions(
      const std::u16string& extension_name_for_display,
      base::OnceClosure on_complete,
      const AccountInfo& account_info_for_promos,
      content::WebContents* contents);

  // Shows the WebUI version of the signout confirmation prompt with the given
  // `prompt_variant` and calls `callback` when the user accepts or closes the
  // prompt.
  void ShowSignoutConfirmationPrompt(
      ChromeSignoutConfirmationPromptVariant prompt_variant,
      size_t unsynced_data_count,
      SignoutConfirmationCallback callback);

  void OnCrossDeviceSigninQrBubbleAnchorResolved(
      GURL qr_code_url,
      CrossDeviceSigninPromoEntryPoint entry_point,
      const CoreAccountId& expected_account_id,
      base::OnceClosure explicit_dismissal_callback);

  // Runs synchronously when the cross-device sign-in QR code bubble widget
  // closes. Static so `explicit_dismissal_callback` and `on_widget_closing` run
  // even after `controller` is destroyed. On `kLostFocus`, retains
  // `flush_anchor_state` until the widget is destroyed by `DeleteSoon()`.
  static void OnCrossDeviceSigninQrBubbleClosing(
      base::WeakPtr<SigninViewController> controller,
      base::OnceClosure explicit_dismissal_callback,
      base::OnceCallback<void(views::Widget::ClosedReason)> on_widget_closing,
      base::OnceClosure flush_anchor_state,
      views::Widget::ClosedReason reason);

  void OnAccountSwitchingBubbleAnchorResolved(
      const AccountSwitchingBubbleData& bubble_data,
      base::ScopedClosureRunner reset_pending,
      views::BubbleAnchor anchor,
      base::ScopedClosureRunner keep_visible);

  void OnAccountSwitchingConfirmationBubbleAnchorResolved(
      const CoreAccountId& expected_account_id,
      AccountInfo previous_account,
      base::ScopedClosureRunner reset_pending,
      views::BubbleAnchor anchor,
      base::ScopedClosureRunner keep_visible);

  void OnAccountSwitchingBubbleClosed(views::Widget::ClosedReason reason);

  // Resolves the avatar button anchor and shows the Dice web sign-in
  // interception bubble once the button is visible. `CloseInterceptBubble()`
  // must be called before calling this method.
  void RequestInterceptionBubble(
      const WebSigninInterceptor::Delegate::BubbleParameters& bubble_parameters,
      base::OnceCallback<void(SigninInterceptionResult)> callback);

  void OnInterceptionBubbleAnchorResolved(
      views::BubbleAnchor anchor,
      base::ScopedClosureRunner keep_visible);

  void DismissPendingInterceptBubbleForIneligibleUser();

  void OnChromeSigninBubbleResult(const CoreAccountInfo& account,
                                  signin_metrics::AccessPoint access_point,
                                  SigninInterceptionResult result);

  void CloseInterceptBubble();
  void CloseActiveBubbles();
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

  // Helper to create an on close callback for `SigninModalDialog`.
  base::OnceClosure GetOnModalDialogClosedCallback();

  Profile* GetProfile();
  TabStripModel* GetTabStripModel();

  // BrowserWindowInterface owning this controller.
  const raw_ref<BrowserWindowInterface> browser_;

  const raw_ref<Profile> profile_;
  const raw_ref<TabStripModel> tab_strip_model_;

  // Currently displayed modal dialog, or nullptr if none is displayed.
  std::unique_ptr<SigninModalDialog> dialog_;

  // Stores the active bubble widget, if one is currently shown.
  // New bubble promos/UIs should use this widget, whereas modal dialogs should
  // use `dialog_`. Note that bubbles managed by this widget are completely
  // decoupled from the modal dialogs.
  std::unique_ptr<views::Widget> bubble_widget_;

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  class PendingInterceptBubble;
  class ScopedInterceptBubbleHandle;

  std::unique_ptr<NewTabWebContentsObserver> new_tab_web_contents_observer_;

  // TODO(crbug.com/564793759): Encapsulate QR bubble state and lifetime into a
  // dedicated helper.
  // Pending state while waiting for the QR bubble anchor to resolve.
  base::OnceClosure pending_qr_bubble_closing_callback_;
  std::unique_ptr<CrossDeviceSigninQrBubbleAnchor> pending_qr_bubble_anchor_;
  // Whether a cross-device sign-in QR code bubble owned by this controller is
  // open or resolving its anchor.
  bool is_showing_qr_bubble_ = false;
  // Weak-bound callback retained when a `kLostFocus` close defers widget
  // destruction to `DeleteSoon()`, so `CloseBubbleSignin()` /
  // `CloseCrossDeviceSigninQrBubble()` can flush its omnibox anchor state
  // synchronously before a replacement bubble claims it. May be stale (a
  // no-op) once the widget has been destroyed.
  base::OnceClosure flush_closing_qr_bubble_anchor_state_;

  // Pending callback while waiting for the avatar anchor of the Smart Account
  // Switching prompt bubble.
  base::OnceCallback<void(signin::AccountSwitchingPromoResult)>
      pending_account_switching_bubble_callback_;
  // True while waiting for the avatar anchor of the Smart Account Switching
  // post-switch confirmation bubble.
  bool is_pending_account_switching_confirmation_bubble_ = false;

  // State for the active or pending Dice web sign-in interception bubble.
  std::unique_ptr<PendingInterceptBubble> pending_intercept_bubble_;
  base::WeakPtr<DiceWebSigninInterceptionBubbleView> intercept_bubble_;
#endif

  base::ObserverList<Observer> observer_list_;

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Invalidated in `CloseInterceptBubble()` to cancel pending anchor,
  // eligibility, result, and handle-close callbacks for a closed or preempted
  // interception bubble.
  base::WeakPtrFactory<SigninViewController> intercept_bubble_weak_factory_{
      this};
  // Invalidated when closing or preempting the Smart Account Switching prompt
  // bubble to cancel pending anchor resolution, late widget-close
  // notifications, and scoped close handles.
  base::WeakPtrFactory<SigninViewController>
      account_switching_bubble_weak_factory_{this};
#endif
  base::WeakPtrFactory<SigninViewController> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_SIGNIN_SIGNIN_VIEW_CONTROLLER_H_
