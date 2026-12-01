// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_DICE_INTERCEPTED_SESSION_STARTUP_HELPER_H_
#define CHROME_BROWSER_SIGNIN_DICE_INTERCEPTED_SESSION_STARTUP_HELPER_H_

#include <vector>

#include "base/cancelable_callback.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "components/signin/core/browser/account_reconcilor.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "content/public/browser/web_contents_observer.h"
#include "google_apis/gaia/core_account_id.h"

inline constexpr char kDiceLinkedAccountsLatencyNewProfileOAuthMultiLogin[] =
    "Signin.Dice.LinkedAccounts.Latency.NewProfileOAuthMultiLogin";
inline constexpr char kDiceLinkedAccountsNewProfileOAuthMultiLoginResult[] =
    "Signin.Dice.LinkedAccounts.NewProfileOAuthMultiLoginResult";
inline constexpr char kSigninInterceptDestinationUrlResolution[] =
    "Signin.Intercept.DestinationUrlResolution";

class GURL;

namespace content {
class WebContents;
}

namespace signin {
class AccountsInCookieJarInfo;
class IdentityManager;
enum class SetAccountsInCookieResult;
}

class BrowserWindowInterface;
class GoogleServiceAuthError;
class Profile;

// Called when the user accepted the dice signin interception and the new
// profile has been created. Creates a new browser and moves the intercepted tab
// to the new browser.
// It is assumed that the account is already in the profile, but not necessarily
// in the content area (cookies).
class DiceInterceptedSessionStartupHelper
    : public signin::IdentityManager::Observer,
      public AccountReconcilor::Observer {
 public:
  // Timeout while waiting for the account to be added to the cookies in the
  // target profile before moving the tab without cookies.
  static constexpr base::TimeDelta kCookieUpdateTimeout = base::Seconds(12);

  // Outcome of the OAuthMultiLogin call that adds the accounts to the cookies
  // of the new profile.
  //
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(DiceLinkedAccountsNewProfileOAuthMultiLoginResult)
  enum class NewProfileOAuthMultiLoginResult {
    kSuccess = 0,
    kTransientError = 1,
    kPersistentError = 2,
    // OAuthMultiLogin did not complete before the timeout. The tab is moved to
    // the new profile without waiting for the cookies.
    kTimedOut = 3,
    kMaxValue = kTimedOut,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:DiceLinkedAccountsNewProfileOAuthMultiLoginResult)

  // Outcome of resolving the destination URL when moving an intercepted tab to
  // the destination profile.
  //
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(SigninInterceptDestinationUrlResolution)
  enum class DestinationUrlResolution {
    kInvalidUrlFallbackToNtp = 0,
    kSanitizationDisabledKeepUrl = 1,
    kNonGaiaHttpOrHttpsKeepUrl = 2,
    kNonGaiaNonHttpOrHttpsFallbackToNtp = 3,
    kGaiaWithoutContinueFallbackToNtp = 4,
    kGaiaAllowedContinueUrl = 5,
    kGaiaSameOriginContinueFallbackToNtp = 6,
    kGaiaDisallowedContinueFallbackToNtp = 7,
    kMaxValue = kGaiaDisallowedContinueFallbackToNtp,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:SigninInterceptDestinationUrlResolution)

  // |profile| is the new profile that was created after signin interception.
  // |account_id| is the main account for the profile, it's already in the
  // profile.
  // |tab_to_move| is the tab where the interception happened, in the source
  // profile.
  DiceInterceptedSessionStartupHelper(Profile* profile,
                                      bool is_new_profile,
                                      CoreAccountId account_id,
                                      content::WebContents* tab_to_move);

  ~DiceInterceptedSessionStartupHelper() override;

  DiceInterceptedSessionStartupHelper(
      const DiceInterceptedSessionStartupHelper&) = delete;
  DiceInterceptedSessionStartupHelper& operator=(
      const DiceInterceptedSessionStartupHelper&) = delete;

  // Start up the session. Can only be called once. `callback` is invoked once
  // the tab movement has completed with the browser window that was created or
  // reused, or nullptr if browser creation failed.
  void Startup(base::OnceCallback<void(BrowserWindowInterface*)> callback);

  // Resolves the destination URL to open in the destination browser (new or
  // existing profile) when moving the intercepted tab, and records the outcome
  // to `Signin.Intercept.DestinationUrlResolution` on each call.
  // - Empty or invalid URLs return the New Tab Page (even if the killswitch
  //   `kDiceInterceptSanitizeGaiaUrl` is disabled).
  // - When `kDiceInterceptSanitizeGaiaUrl` is disabled, returns valid URLs
  //   unchanged.
  // - When `kDiceInterceptSanitizeGaiaUrl` is enabled:
  //   - Non-Gaia HTTP(S) URLs are returned unchanged.
  //   - Non-Gaia non-HTTP(S) URLs return the New Tab Page.
  //   - Gaia URLs return the `continue` query parameter if it is a valid HTTPS
  //     `google.<TLD>` or `youtube.<TLD>` URL on a standard port without
  //     credentials and not on the Gaia origin, or the New Tab Page otherwise.
  static GURL GetDestinationURLForInterceptedTab(const GURL& intercepted_url);

  // signin::IdentityManager::Observer:
  void OnAccountsInCookieUpdated(
      const signin::AccountsInCookieJarInfo& accounts_in_cookie_jar_info,
      const GoogleServiceAuthError& error) override;

  // AccountReconcilor::Observer:
  void OnStateChanged(signin_metrics::AccountReconcilorState state) override;

 private:
  // For new profiles, the account is added directly using multilogin.
  // `accounts_to_send` starts with the primary account of the profile.
  void StartupMultilogin(signin::IdentityManager* identity_manager,
                         std::vector<CoreAccountId> accounts_to_send);

  // For existing profiles, simply wait for the reconcilor to update the
  // accounts.
  void StartupReconcilor(signin::IdentityManager* identity_manager);

  // Called when multilogin completes. `timer` was started right before the
  // multilogin call and `num_accounts` is the number of accounts sent.
  void OnSetAccountInCookieCompleted(base::ElapsedTimer timer,
                                     size_t num_accounts,
                                     signin::SetAccountsInCookieResult result);

  // Called when the account is still not in the cookies after the timeout.
  // `num_accounts` is the number of accounts sent to multilogin, or 0 if
  // multilogin is not used.
  void OnCookieUpdateTimeout(size_t num_accounts);

  // Entry point to move the intercepted tab to the new/target profile.
  // This method synchronously disconnects all observers to avoid receiving
  // further events, and then schedules the actual tab movement asynchronously
  // (via PerformMoveTab) to avoid observer reentrancy issues in
  // AccountReconcilor.
  void MoveTab();

  // Performs the actual tab movement and browser creation. Called
  // asynchronously from MoveTab().
  void PerformMoveTab();

  const raw_ptr<Profile> profile_;
  base::WeakPtr<content::WebContents> web_contents_;
  bool use_multilogin_;
  CoreAccountId account_id_;
  base::OnceCallback<void(BrowserWindowInterface*)> callback_;
  bool reconcile_error_encountered_ = false;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      accounts_in_cookie_observer_{this};
  base::ScopedObservation<AccountReconcilor, AccountReconcilor::Observer>
      reconcilor_observer_{this};
  std::unique_ptr<AccountReconcilor::Lock> reconcilor_lock_;
  // Timeout while waiting for the account to be added to the cookies in the new
  // profile.
  base::CancelableOnceCallback<void()> on_cookie_update_timeout_;

  base::WeakPtrFactory<DiceInterceptedSessionStartupHelper> weak_factory_{this};
};

#endif  // CHROME_BROWSER_SIGNIN_DICE_INTERCEPTED_SESSION_STARTUP_HELPER_H_
