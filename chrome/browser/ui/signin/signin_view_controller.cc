// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/signin/signin_view_controller.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/scoped_observation.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_ui_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/dialogs/browser_dialogs.h"
#include "chrome/browser/ui/profiles/signin_intercept_first_run_experience_dialog.h"
#include "chrome/browser/ui/signin/cross_device_signin_qr_bubble.h"
#include "chrome/browser/ui/signin/signin_modal_dialog.h"
#include "chrome/browser/ui/signin/signin_modal_dialog_impl.h"
#include "chrome/browser/ui/signin/signin_view_controller_delegate.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_user_gesture_details.h"
#include "chrome/browser/ui/webui/signin/signin_url_utils.h"
#include "chrome/browser/ui/webui/signin/signin_utils.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/account_list_utils.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "components/sync/base/data_type_histogram.h"
#include "content/public/browser/web_contents.h"
#include "extensions/buildflags/buildflags.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_id.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/search_engines/ui_thread_search_terms_data.h"
#include "chrome/browser/signin/account_consistency_mode_manager.h"
#include "chrome/browser/signin/account_switching_manager.h"
#include "chrome/browser/signin/account_switching_metrics.h"
#include "chrome/browser/signin/dice_tab_helper.h"
#include "chrome/browser/signin/logout_tab_helper.h"
#include "chrome/browser/signin/signin_promo.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/dialogs/browser_dialogs.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/signin/account_switching_bubble.h"
#include "chrome/browser/ui/signin/account_switching_confirmation_bubble.h"
#include "chrome/browser/ui/signin/account_switching_switch_back_confirmation_dialog.h"
#include "chrome/browser/ui/signin/chrome_signout_confirmation_prompt.h"
#include "chrome/browser/ui/singleton_tabs.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button.h"
#include "chrome/browser/ui/views/profiles/dice_web_signin_interception_bubble_view.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/signin/public/base/account_consistency_method.h"
#include "components/signin/public/browser/account_preview_data_service.h"
#include "components/signin/public/identity_manager/accounts_mutator.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/device_info_sync_service.h"
#include "components/sync_device_info/device_info_tracker.h"
#include "content/public/browser/navigation_handle.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_urls.h"
#include "google_apis/google_api_keys.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/views/view_utils.h"
#include "url/url_constants.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/extensions/sync/account_extension_tracker.h"
#include "chrome/browser/extensions/sync/extension_sync_util.h"
#include "extensions/common/extension.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/webui/signin/signin_ui_error.h"
#endif  // !BUILDFLAG(IS_CHROMEOS)

namespace {

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
class NewTabWebContentsObserver : public content::WebContentsObserver {
 public:
  explicit NewTabWebContentsObserver(
      content::WebContents* web_contents,
      base::OnceCallback<void(content::WebContents*)> callback)
      : callback_(std::move(callback)) {
    this->Observe(web_contents);
  }

  ~NewTabWebContentsObserver() override { Notify(nullptr); }

  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (!callback_) {
      return;
    }
    if (SigninViewController::IsNTPTab(navigation_handle->GetWebContents())) {
      Notify(navigation_handle->GetWebContents());
    }
  }

  void WebContentsDestroyed() override { Notify(nullptr); }

 private:
  void Notify(content::WebContents* web_contents) {
    if (callback_) {
      std::move(callback_).Run(web_contents);
      // `this` might be destroyed.
    }
  }
  base::OnceCallback<void(content::WebContents*)> callback_;
};

// Opens a new tab on `url` (which `Navigate()` may redirect to another tabbed
// browser if `browser` cannot host tabs) or reuses the current tab if it is the
// NTP. Returns the started navigation handle, or null if the navigation could
// not be started.
[[nodiscard]] base::WeakPtr<content::NavigationHandle> ShowTabOverwritingNTP(
    BrowserWindowInterface* browser,
    TabStripModel* tab_strip_model,
    const GURL& url) {
  NavigateParams params(browser, url, ui::PAGE_TRANSITION_AUTO_BOOKMARK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  params.user_gesture = false;
  params.tabstrip_add_types |= AddTabTypes::ADD_INHERIT_OPENER;

  content::WebContents* contents = tab_strip_model->GetActiveWebContents();
  if (contents) {
    const GURL& contents_url = contents->GetVisibleURL();
    if (contents_url == chrome::ChromeUINewTabURLAsGURL() ||
        search::IsInstantNTP(contents) || contents_url == url::kAboutBlankURL) {
      params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
    }
  }

  return Navigate(&params);
}

// Returns the index of an existing re-usable Dice signin tab, or -1.
int FindDiceSigninTab(TabStripModel* tab_strip, const GURL& signin_url) {
  int tab_count = tab_strip->count();
  for (int tab_index = 0; tab_index < tab_count; ++tab_index) {
    content::WebContents* web_contents = tab_strip->GetWebContentsAt(tab_index);
    DiceTabHelper* tab_helper = DiceTabHelper::FromWebContents(web_contents);
    if (tab_helper && tab_helper->signin_url() == signin_url &&
        tab_helper->IsChromeSigninPage()) {
      return tab_index;
    }
  }
  return -1;
}

// Returns if account extensions should be shown in the signout confirmation
// prompt. If true, this will force the prompt to show before signing out.
bool ShowAccountExtensionsOnSignout(Profile* profile) {
#if BUILDFLAG(ENABLE_EXTENSIONS)
  // Do not sign out immediately if the user has account extensions.
  if (extensions::AccountExtensionTracker* tracker =
          extensions::AccountExtensionTracker::Get(profile)) {
    return !tracker->GetSignedInAccountExtensions().empty();
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

  return false;
}

// Called from `SignoutOrReauthWithPrompt()` after the user made a choice on the
// confirmation dialog.
void HandleSignoutConfirmationChoice(
    base::WeakPtr<BrowserWindowInterface> browser,
    signin_metrics::AccessPoint reauth_access_point,
    signin_metrics::ProfileSignout profile_signout_source,
    signin_metrics::SourceForRefreshTokenOperation token_signout_source,
    ChromeSignoutConfirmationChoice user_choice,
    bool uninstall_account_extensions_on_signout) {
  if (!browser) {
    return;
  }

  Profile* profile = browser->GetProfile();
  switch (user_choice) {
    case ChromeSignoutConfirmationChoice::kCancelSignout:
      return;
    case ChromeSignoutConfirmationChoice::kCancelSignoutAndReauth:
      signin_ui_util::ShowReauthForPrimaryAccountWithAuthError(
          profile, reauth_access_point);
      return;
    case ChromeSignoutConfirmationChoice::kSignout: {
#if BUILDFLAG(ENABLE_EXTENSIONS)
      extensions::AccountExtensionTracker::Get(profile)
          ->set_uninstall_account_extensions_on_signout(
              uninstall_account_extensions_on_signout);
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

      signin::IdentityManager* identity_manager =
          IdentityManagerFactory::GetForProfile(profile);
      // Sign out from all accounts on the web if needed.
      signin::AccountsInCookieJarInfo accounts_in_cookies =
          identity_manager->GetAccountsInCookieJar();
      if (!accounts_in_cookies.AreAccountsFresh() ||
          !accounts_in_cookies.GetPotentiallyInvalidSignedInAccounts()
               .empty()) {
        SigninViewController::From(browser.get())
            ->ShowGaiaLogoutTab(token_signout_source);
      }

      // In Uno, Gaia logout tab invalidating the account will lead to a sign
      // in paused state. Unset the primary account to ensure it is removed
      // from chrome. The `AccountReconcilor` will revoke refresh tokens for
      // accounts not in the Gaia cookie on next reconciliation.
      identity_manager->GetPrimaryAccountMutator()
          ->RemovePrimaryAccountButKeepTokens(profile_signout_source);

      return;
    }
  }
}

// Parameters of the Dice signin tab opened by
// `SigninViewController::ShowEnableHistorySyncTab()` and
// `SigninViewController::ShowDiceAddAccountTab()`.
struct DiceSigninTabParams {
  signin_metrics::Reason reason = signin_metrics::Reason::kUnknownReason;
  std::string email_hint;
  GURL redirect_url;
};

// URL of the Gaia page loaded in the Dice signin tab, with the information
// needed to record metrics if it is loaded.
struct DiceSigninUrlInfo {
  GURL url;
  // Set if the cookie jar was checked to select the reauth URL.
  std::optional<signin::ReauthProceedToChallengeResult>
      reauth_proceed_to_challenge_result;
};

// Returns the URL of the Gaia page loaded in the Dice signin tab. Does not
// record metrics: the caller records them if it loads the URL.
DiceSigninUrlInfo GetSigninUrlForDiceSigninTab(
    const signin::IdentityManager& identity_manager,
    const DiceSigninTabParams& params) {
  // We would like to redirect to the NTP, but it's not possible through the
  // `continue_url`, because Gaia cannot redirect to chrome:// URLs. Use the
  // google base URL instead here, and the `DiceTabHelper` redirect to the NTP
  // later.
  // Note: Gaia rejects some continue URLs as invalid and responds with HTTP
  // error 400. This seems to happen in particular if the continue URL is not a
  // Google-owned domain. Chrome cannot enforce that only valid URLs are used,
  // because the set of valid URLs is not specified.
  const GURL continue_url =
      (params.redirect_url.is_empty() ||
       !params.redirect_url.SchemeIsHTTPOrHTTPS())
          ? GURL(UIThreadSearchTermsData().GoogleBaseURLValue())
          : params.redirect_url;

  // Use the add account URL if it's a reauthentication, or if we are adding a
  // secondary account and already have a primary account.
  // TODO(crbug.com/425645725): Investigates simplifying the params such as the
  // signin_reason and its available values.
  const bool is_reauth =
      params.reason == signin_metrics::Reason::kReauthentication;

  // For reauth, use `/AccountChooser` with the "Proceed To Challenge"
  // capability so Gaia skips the identifier page and directly shows the
  // challenge (e.g. password) page, unless the cookie jar shows that Gaia
  // would complete the flow without a new sign-in.
  std::optional<signin::ReauthProceedToChallengeResult> reauth_result;
  if (is_reauth && !params.email_hint.empty() &&
      base::FeatureList::IsEnabled(switches::kReauthSkipIdentifierPage)) {
    reauth_result = signin::GetReauthProceedToChallengeResult(
        params.email_hint, identity_manager.GetAccountsInCookieJar());
    if (reauth_result ==
            signin::ReauthProceedToChallengeResult::kProceedToChallenge ||
        reauth_result ==
            signin::ReauthProceedToChallengeResult::kAccountNotInCookies) {
      return {.url = signin::GetChromeReauthURL({.email = params.email_hint,
                                                 .continue_url = continue_url,
                                                 .proceed_to_challenge = true}),
              .reauth_proceed_to_challenge_result = reauth_result};
    }
  }

  bool use_add_account_url =
      is_reauth ||
      (params.reason == signin_metrics::Reason::kAddSecondaryAccount &&
       identity_manager.HasPrimaryAccount(signin::ConsentLevel::kSignin));

  if (use_add_account_url) {
    return {
        .url = signin::GetAddAccountURLForDice(params.email_hint, continue_url),
        .reauth_proceed_to_challenge_result = reauth_result};
  }

  signin::ChromeSyncUrlArgs sync_url_args{.email = params.email_hint,
                                          .continue_url = continue_url};
  return {.url = signin::GetChromeSyncURLForDice(sync_url_args)};
}

DiceSigninTabParams GetEnableHistorySyncTabParams(
    const signin::IdentityManager& identity_manager,
    const std::string& email_hint) {
  DiceSigninTabParams params{
      .reason = signin_metrics::Reason::kSigninPrimaryAccount,
      .email_hint = email_hint,
      .redirect_url = chrome::ChromeUINewTabURLAsGURL()};
  if (identity_manager.HasPrimaryAccount(signin::ConsentLevel::kSync)) {
    // Avoids asking for the Sync consent as it has been already given.
    params.reason = signin_metrics::Reason::kReauthentication;
    params.email_hint =
        identity_manager.GetPrimaryAccountInfo(signin::ConsentLevel::kSync)
            .email;
    CHECK(email_hint.empty() ||
              gaia::AreEmailsSame(email_hint, params.email_hint),
          base::NotFatalUntil::M162);
  }
  return params;
}

DiceSigninTabParams GetDiceAddAccountTabParams(
    const signin::IdentityManager& identity_manager,
    const std::string& email_hint) {
  DiceSigninTabParams params{
      .reason =
          identity_manager.HasPrimaryAccount(signin::ConsentLevel::kSignin)
              ? signin_metrics::Reason::kAddSecondaryAccount
              : signin_metrics::Reason::kSigninPrimaryAccount,
      .email_hint = email_hint};
  if (!email_hint.empty() &&
      !identity_manager.FindExtendedAccountInfoByEmailAddress(email_hint)
           .IsEmpty()) {
    // If the account is already known, this is a reauth. Besides metrics, this
    // selects the reauth/add-account Gaia URL, and (when signed out) means the
    // tab does not track a Chrome sign-in flow in `DiceTabHelper`.
    params.reason = signin_metrics::Reason::kReauthentication;
  }
  return params;
}

ChromeSignoutConfirmationPromptVariant GetSignoutConfirmationPromptVariant(
    size_t unsynced_data_count,
    bool is_bookmarks_limit_exceeded,
    bool needs_reauth) {
  if (unsynced_data_count == 0 && !is_bookmarks_limit_exceeded) {
    return ChromeSignoutConfirmationPromptVariant::kNoUnsyncedData;
  }

  if (needs_reauth) {
    return ChromeSignoutConfirmationPromptVariant::
        kUnsyncedDataWithReauthButton;
  }

  if (unsynced_data_count > 0) {
    return ChromeSignoutConfirmationPromptVariant::kUnsyncedData;
  }

  CHECK(is_bookmarks_limit_exceeded);
  return ChromeSignoutConfirmationPromptVariant::kTooManyBookmarks;
}

bool HasValidRefreshToken(const signin::IdentityManager* identity_manager,
                          const CoreAccountId& account_id) {
  return identity_manager && !account_id.empty() &&
         identity_manager->HasAccountWithRefreshToken(account_id) &&
         !identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
             account_id);
}

CoreAccountInfo GetValidPrimaryAccount(
    const signin::IdentityManager* identity_manager) {
  const CoreAccountInfo primary_account =
      identity_manager ? identity_manager->GetPrimaryAccountInfo(
                             signin::ConsentLevel::kSignin)
                       : CoreAccountInfo();
  if (primary_account.IsEmpty() || primary_account.email.empty() ||
      !HasValidRefreshToken(identity_manager, primary_account.account_id)) {
    return CoreAccountInfo();
  }
  return primary_account;
}

// Returns the form factor of the most recently updated remote device where the
// current account is signed in to Chrome, or `std::nullopt` if none is
// available.
std::optional<syncer::DeviceInfo::FormFactor>
GetMostRecentRemoteChromeDeviceFormFactor(Profile* profile) {
  syncer::DeviceInfoSyncService* device_info_sync_service =
      DeviceInfoSyncServiceFactory::GetForProfile(profile);
  const syncer::DeviceInfoTracker* device_info_tracker =
      device_info_sync_service
          ? device_info_sync_service->GetDeviceInfoTracker()
          : nullptr;
  if (!device_info_tracker) {
    return std::nullopt;
  }

  const syncer::DeviceInfo* most_recent_device = nullptr;
  for (const syncer::DeviceInfo* device_info :
       device_info_tracker->GetAllChromeDeviceInfo()) {
    if (device_info_tracker->IsRecentLocalCacheGuid(device_info->guid())) {
      continue;
    }
    if (!most_recent_device ||
        device_info->last_updated_timestamp() >
            most_recent_device->last_updated_timestamp()) {
      most_recent_device = device_info;
    }
  }
  if (!most_recent_device) {
    return std::nullopt;
  }
  return most_recent_device->form_factor();
}

bool IsVisibleAvatarButtonAnchor(const views::BubbleAnchor& anchor) {
  if (const views::View* anchor_view = anchor.GetIfView()) {
    return views::IsViewClass<AvatarToolbarButton>(anchor_view) &&
           anchor_view->IsDrawn();
  }
  if (const ui::TrackedElement* anchor_element = anchor.GetIfElement()) {
    return anchor_element->identifier() == kToolbarAvatarButtonElementId;
  }
  return false;
}

#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

}  // namespace

#if BUILDFLAG(ENABLE_DICE_SUPPORT)

class SigninViewController::ScopedInterceptBubbleHandle
    : public ScopedWebSigninInterceptionBubbleHandle {
 public:
  explicit ScopedInterceptBubbleHandle(base::OnceClosure on_destroy)
      : on_destroy_(std::move(on_destroy)) {}

  ~ScopedInterceptBubbleHandle() override {
    if (on_destroy_) {
      std::move(on_destroy_).Run();
    }
  }

 private:
  base::OnceClosure on_destroy_;
};

class SigninViewController::PendingInterceptBubble
    : public signin::IdentityManager::Observer {
 public:
  PendingInterceptBubble(
      signin::IdentityManager* identity_manager,
      const WebSigninInterceptor::Delegate::BubbleParameters& bubble_parameters,
      base::OnceCallback<void(SigninInterceptionResult)> callback,
      base::OnceClosure on_user_not_eligible)
      : bubble_parameters_(bubble_parameters),
        callback_(std::move(callback)),
        on_user_not_eligible_(std::move(on_user_not_eligible)) {
    if (identity_manager) {
      identity_manager_observation_.Observe(identity_manager);
    }
  }

  ~PendingInterceptBubble() override = default;

  const WebSigninInterceptor::Delegate::BubbleParameters& bubble_parameters()
      const {
    return bubble_parameters_;
  }

  base::OnceCallback<void(SigninInterceptionResult)> TakeCallback() {
    return std::move(callback_);
  }

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override {
    if (bubble_parameters_.IsChromeSignin() &&
        event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) ==
            signin::PrimaryAccountChangeEvent::Type::kSet &&
        on_user_not_eligible_) {
      NotifyUserNotEligible();
    }
  }

  void OnExtendedAccountInfoRemoved(const AccountInfo& info) override {
    if (info.GetAccountId() ==
            bubble_parameters_.intercepted_account.GetAccountId() &&
        on_user_not_eligible_) {
      NotifyUserNotEligible();
    }
  }

  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override {
    identity_manager_observation_.Reset();
  }

 private:
  void NotifyUserNotEligible() {
    identity_manager_observation_.Reset();
    base::OnceClosure callback = std::move(on_user_not_eligible_);
    // `callback` destroys `this`; do not access members afterward.
    std::move(callback).Run();
  }

  WebSigninInterceptor::Delegate::BubbleParameters bubble_parameters_;
  base::OnceCallback<void(SigninInterceptionResult)> callback_;
  base::OnceClosure on_user_not_eligible_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
};

#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(SigninViewController,
                                      kSignoutConfirmationDialogViewElementId);

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(SigninViewController,
                                      kHistorySyncOptinViewId);

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(SigninViewController, kSigninErrorViewId);

DEFINE_USER_DATA(SigninViewController);

// static
SigninViewController* SigninViewController::From(
    BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

SigninViewController::SigninViewController(BrowserWindowInterface* browser,
                                           Profile* profile,
                                           TabStripModel* tab_strip_model)
    : scoped_unowned_user_data_(browser->GetUnownedUserDataHost(), *this),
      browser_(CHECK_DEREF(browser)),
      profile_(CHECK_DEREF(profile)),
      tab_strip_model_(CHECK_DEREF(tab_strip_model)) {}

SigninViewController::~SigninViewController() = default;

void SigninViewController::TearDownPreBrowserWindowDestruction() {
  CloseModalSignin();
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  CloseActiveBubbles();
#else
  CloseBubbleSignin();
#endif
}

void SigninViewController::AddObserver(
    SigninViewController::Observer* observer) {
  observer_list_.AddObserver(observer);
}

void SigninViewController::RemoveObserver(
    SigninViewController::Observer* observer) {
  observer_list_.RemoveObserver(observer);
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)

// static
bool SigninViewController::IsNTPTab(content::WebContents* contents) {
  if (!contents) {
    return false;
  }
  const GURL& contents_url = contents->GetVisibleURL();
  return contents_url == chrome::ChromeUINewTabURLAsGURL() ||
         search::IsInstantNTP(contents) || contents_url == url::kAboutBlankURL;
}

// static
bool SigninViewController::HasDiceSigninTabForExtensions(
    Profile* profile,
    bool enable_history_sync,
    const std::string& email_hint) {
  CHECK(profile);
  std::optional<GURL> signin_url;
  bool found = false;
  ProfileBrowserCollection::GetForProfile(profile)->ForEach(
      [&](BrowserWindowInterface* browser) {
        // Only check open tabbed browsers.
        if (browser->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
            browser->IsDeleteScheduled()) {
          return true;  // Continue iterating.
        }
        TabStripModel* tab_strip = browser->GetTabStripModel();
        for (int tab_index = 0; tab_index < tab_strip->count(); ++tab_index) {
          DiceTabHelper* tab_helper = DiceTabHelper::FromWebContents(
              tab_strip->GetWebContentsAt(tab_index));
          // Ignore tabs that are not currently on a Chrome signin page.
          if (!tab_helper || !tab_helper->IsChromeSigninPage()) {
            continue;
          }
          // Lazily compute the signin URL, as it may query the Gaia cookies.
          if (!signin_url) {
            const signin::IdentityManager& identity_manager =
                CHECK_DEREF(IdentityManagerFactory::GetForProfile(profile));
            const DiceSigninTabParams params =
                enable_history_sync
                    ? GetEnableHistorySyncTabParams(identity_manager,
                                                    email_hint)
                    : GetDiceAddAccountTabParams(identity_manager, email_hint);
            signin_url =
                GetSigninUrlForDiceSigninTab(identity_manager, params).url;
          }
          if (tab_helper->signin_url() == *signin_url) {
            found = true;
            return false;  // Stop iterating.
          }
        }
        return true;  // Continue iterating.
      });
  return found;
}

void SigninViewController::ShowModalInterceptFirstRunExperienceDialog(
    const CoreAccountId& account_id,
    signin_metrics::AccessPoint access_point,
    const SigninInterceptFirstRunExperienceOptions& options,
    base::OnceClosure on_close_callback) {
  CloseModalSignin();
  base::OnceClosure modal_closed_callback = GetOnModalDialogClosedCallback();
  if (on_close_callback) {
    // Post `on_close_callback` asynchronously so it does not run synchronously
    // inside `Show()` (when `raw_dialog->Show()` closes immediately) or midway
    // through `CloseModalSignin()` before observers are notified and
    // `CHECK(!dialog_)` runs.
    modal_closed_callback = std::move(modal_closed_callback)
                                .Then(base::BindPostTaskToCurrentDefault(
                                    std::move(on_close_callback)));
  }
  auto fre_dialog = std::make_unique<SigninInterceptFirstRunExperienceDialog>(
      &browser_.get(), account_id, access_point, options,
      std::move(modal_closed_callback));
  SigninInterceptFirstRunExperienceDialog* raw_dialog = fre_dialog.get();
  // Casts pointer to a base class.
  dialog_ = std::move(fre_dialog);
  raw_dialog->Show();
}

void SigninViewController::SignoutOrReauthWithPrompt(
    signin_metrics::AccessPoint reauth_access_point,
    signin_metrics::ProfileSignout profile_signout_source,
    signin_metrics::SourceForRefreshTokenOperation token_signout_source) {
  CHECK(profile_->IsRegularProfile());
  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(GetProfile());
  base::OnceCallback<void(absl::flat_hash_map<syncer::DataType, size_t>)>
      signout_prompt_with_datatypes = base::BindOnce(
          &SigninViewController::SignoutOrReauthWithPromptWithUnsyncedDataTypes,
          weak_ptr_factory_.GetWeakPtr(), reauth_access_point,
          profile_signout_source, token_signout_source);
  // Fetch the unsynced datatypes, as this is required to decide whether the
  // confirmation prompt is needed.
  if (sync_service) {
    sync_service->GetTypesWithUnsyncedData(
        syncer::TypesRequiringUnsyncedDataCheckOnSignout(),
        std::move(signout_prompt_with_datatypes));
    return;
  }
  // No sync service pass empty datatypes.
  std::move(signout_prompt_with_datatypes)
      .Run(absl::flat_hash_map<syncer::DataType, size_t>());
}

void SigninViewController::MaybeShowChromeSigninDialogForExtensions(
    const std::u16string& extension_name_for_display,
    base::OnceClosure on_complete) {
  // TODO(b/321900930): Consider using `CHECK()` instead on `DVLOG()`.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(GetProfile());
  if (identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    DVLOG(1) << "Chrome is already signed in.";
    std::move(on_complete).Run();
    return;
  }

  AccountInfo account_info_for_promos = signin::GetSingleAccountForPromos(
      IdentityManagerFactory::GetForProfile(GetProfile()),
      AccountPreviewDataServiceFactory::GetForProfile(GetProfile()),
      g_browser_process->local_state());
  if (account_info_for_promos.IsEmpty()) {
    DVLOG(1) << "The user is not signed in on the web.";
    std::move(on_complete).Run();
    return;
  }

  // Check if there is already a new_tab_page open.
  int ntp_tab_index = TabStripModel::kNoTab;
  const int active_tab_index = tab_strip_model_->active_index();
  const int tab_count = tab_strip_model_->count();
  for (int tab_index = 0; tab_index < tab_count; ++tab_index) {
    content::WebContents* web_contents =
        tab_strip_model_->GetWebContentsAt(tab_index);
    if (web_contents && SigninViewController::IsNTPTab(web_contents)) {
      ntp_tab_index = tab_index;
      // Prefer to keep the active tab if possible.
      if (ntp_tab_index == active_tab_index) {
        break;
      }
    }
  }

  if (ntp_tab_index != TabStripModel::kNoTab) {
    tab_strip_model_->ActivateTabAt(
        ntp_tab_index, TabStripUserGestureDetails(
                           TabStripUserGestureDetails::GestureType::kOther));
    ShowChromeSigninDialogForExtensions(
        extension_name_for_display, std::move(on_complete),
        account_info_for_promos,
        tab_strip_model_->GetWebContentsAt(ntp_tab_index));
    return;
  }

  // Create a new tab page and wait for the navigation to complete.
  NavigateParams params(&browser_.get(), chrome::ChromeUINewTabURLAsGURL(),
                        ui::PAGE_TRANSITION_AUTO_BOOKMARK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  params.user_gesture = false;
  params.tabstrip_add_types |= AddTabTypes::ADD_INHERIT_OPENER;

  content::WebContents* web_contents = Navigate(&params)->GetWebContents();
  // `base::Unretained(this)` is safe as `this` owns
  // `new_tab_web_contents_observer_`.
  base::OnceCallback<void(content::WebContents*)> callback = base::BindOnce(
      &SigninViewController::ShowChromeSigninDialogForExtensions,
      base::Unretained(this), std::u16string(extension_name_for_display),
      std::move(on_complete), account_info_for_promos);

  new_tab_web_contents_observer_ = std::make_unique<NewTabWebContentsObserver>(
      web_contents, std::move(callback));
}

void SigninViewController::ShowModalProfileCustomizationDialog(
    ProfileCustomizationStyle style) {
  CloseModalSignin();
  // The supervised user and profile switch IPHs are about newly signed-in or
  // created profiles, and are not shown when editing an existing profile.
  dialog_ = std::make_unique<SigninModalDialogImpl>(
      SigninViewControllerDelegate::CreateProfileCustomizationDelegate(
          &browser_.get(), style,
          /*show_supervised_user_iph=*/IsProfileCreationStyle(style),
          /*show_profile_switch_iph=*/IsProfileCreationStyle(style)),
      GetOnModalDialogClosedCallback());
}

void SigninViewController::ShowModalSigninEmailConfirmationDialog(
    const std::string& last_email,
    const std::string& email,
    SigninEmailConfirmationDialog::Callback callback) {
  CloseModalSignin();
  content::WebContents* active_contents =
      tab_strip_model_->GetActiveWebContents();
  dialog_ = std::make_unique<SigninModalDialogImpl>(
      SigninEmailConfirmationDialog::AskForConfirmation(
          active_contents, GetProfile(), last_email, email,
          std::move(callback)),
      GetOnModalDialogClosedCallback());
}

void SigninViewController::ShowCrossDeviceSigninQrBubble(
    GURL qr_code_url,
    base::OnceClosure closing_callback,
    CrossDeviceSigninPromoEntryPoint entry_point,
    base::OnceClosure explicit_dismissal_callback) {
  CloseActiveBubbles();
  pending_qr_bubble_closing_callback_ = std::move(closing_callback);
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(GetProfile());
  const CoreAccountId expected_account_id =
      identity_manager
          ? identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin)
          : CoreAccountId();
  pending_qr_bubble_anchor_ =
      ::CreateCrossDeviceSigninQrBubbleAnchor(&*browser_, entry_point);
  is_showing_qr_bubble_ = true;
  pending_qr_bubble_anchor_->ResolveAnchor(base::BindOnce(
      &SigninViewController::OnCrossDeviceSigninQrBubbleAnchorResolved,
      weak_ptr_factory_.GetWeakPtr(), std::move(qr_code_url), entry_point,
      expected_account_id, std::move(explicit_dismissal_callback)));
}

void SigninViewController::OnCrossDeviceSigninQrBubbleAnchorResolved(
    GURL qr_code_url,
    CrossDeviceSigninPromoEntryPoint entry_point,
    const CoreAccountId& expected_account_id,
    base::OnceClosure explicit_dismissal_callback) {
  std::unique_ptr<CrossDeviceSigninQrBubbleAnchor> anchor =
      std::move(pending_qr_bubble_anchor_);
  // Anchor resolution can complete asynchronously (e.g. while an overflowed
  // avatar button pops out). Re-verify that the same primary account is still
  // signed in with a valid refresh token (matching `CrossDeviceSigninQrWebView`
  // `IdentityManager::Observer` checks) before creating the bubble.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(GetProfile());
  const CoreAccountId primary_account_id =
      identity_manager
          ? identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin)
          : CoreAccountId();
  if (expected_account_id.empty() ||
      primary_account_id != expected_account_id ||
      !HasValidRefreshToken(identity_manager, primary_account_id)) {
    anchor.reset();
    is_showing_qr_bubble_ = false;
    base::OnceClosure closing_callback =
        std::move(pending_qr_bubble_closing_callback_);
    if (closing_callback) {
      std::move(closing_callback).Run();
    }
    return;
  }
  CrossDeviceSigninQrBubble qr_bubble = ::CreateCrossDeviceSigninQrBubble(
      &*browser_, std::move(anchor), std::move(qr_code_url),
      std::move(pending_qr_bubble_closing_callback_), entry_point);
  is_showing_qr_bubble_ = true;
  bubble_widget_ = views::BubbleDialogDelegate::CreateBubble(
      qr_bubble.delegate.release(),
      base::BindOnce(&SigninViewController::OnCrossDeviceSigninQrBubbleClosing,
                     AsWeakPtr(), std::move(explicit_dismissal_callback),
                     std::move(qr_bubble.on_widget_closing),
                     std::move(qr_bubble.flush_anchor_state)));
}

// static
void SigninViewController::OnCrossDeviceSigninQrBubbleClosing(
    base::WeakPtr<SigninViewController> controller,
    base::OnceClosure explicit_dismissal_callback,
    base::OnceCallback<void(views::Widget::ClosedReason)> on_widget_closing,
    base::OnceClosure flush_anchor_state,
    views::Widget::ClosedReason reason) {
  if (explicit_dismissal_callback &&
      (reason == views::Widget::ClosedReason::kCloseButtonClicked ||
       reason == views::Widget::ClosedReason::kEscKeyPressed)) {
    std::move(explicit_dismissal_callback).Run();
  }
  if (on_widget_closing) {
    std::move(on_widget_closing).Run(reason);
  }
  if (!controller) {
    return;
  }
  if (reason == views::Widget::ClosedReason::kLostFocus) {
    // Keep the deferred anchor cleanup so a replacement bubble opening before
    // `DeleteSoon()` runs can flush it synchronously.
    if (controller->flush_closing_qr_bubble_anchor_state_) {
      std::move(controller->flush_closing_qr_bubble_anchor_state_).Run();
    }
    controller->flush_closing_qr_bubble_anchor_state_ =
        std::move(flush_anchor_state);
  }
  controller->OnBubbleClosed(reason);
}

base::ScopedClosureRunner SigninViewController::ShowAccountSwitchingBubble(
    const AccountSwitchingBubbleData& bubble_data,
    base::OnceCallback<void(signin::AccountSwitchingPromoResult)> callback) {
  BrowserView* browser_view =
      BrowserView::GetBrowserViewForBrowser(&browser_.get());
  AvatarToolbarButtonInterface* avatar_button =
      browser_view ? browser_view->toolbar_button_provider()
                         ->GetAvatarToolbarButtonInterface()
                   : nullptr;
  if (!avatar_button ||
      !AvatarToolbarButtonInterface::CanShowForProfile(GetProfile())) {
    DVLOG(1) << "Not showing account switching bubble: no avatar button.";
    if (callback) {
      std::move(callback).Run(
          signin::AccountSwitchingPromoResult::kNotDisplayedNoAvatarButton);
    }
    return base::ScopedClosureRunner();
  }

  CloseActiveBubbles();
  pending_account_switching_bubble_callback_ = std::move(callback);
  base::ScopedClosureRunner close_handle(
      base::BindOnce(&SigninViewController::CloseBubbleSignin,
                     account_switching_bubble_weak_factory_.GetWeakPtr()));

  // Cancel the pending promo and report `kNotDisplayedOther` if the avatar
  // button drops the `RunWhenVisible()` callback without running it (e.g.,
  // WebUI toolbar teardown while `SigninViewController` stays alive).
  base::ScopedClosureRunner reset_pending(
      base::BindOnce(&SigninViewController::CloseBubbleSignin,
                     account_switching_bubble_weak_factory_.GetWeakPtr()));
  avatar_button->RunWhenVisible(base::BindOnce(
      &SigninViewController::OnAccountSwitchingBubbleAnchorResolved,
      account_switching_bubble_weak_factory_.GetWeakPtr(), bubble_data,
      std::move(reset_pending)));
  return close_handle;
}

void SigninViewController::OnAccountSwitchingBubbleAnchorResolved(
    const AccountSwitchingBubbleData& bubble_data,
    base::ScopedClosureRunner reset_pending,
    views::BubbleAnchor anchor,
    base::ScopedClosureRunner keep_visible) {
  reset_pending.ReplaceClosure(base::NullCallback());
  auto abort_with_result = [&](signin::AccountSwitchingPromoResult result) {
    keep_visible.RunAndReset();
    account_switching_bubble_weak_factory_.InvalidateWeakPtrs();
    base::OnceCallback<void(signin::AccountSwitchingPromoResult)> callback =
        std::move(pending_account_switching_bubble_callback_);
    if (callback) {
      std::move(callback).Run(result);
    }
  };

  BrowserView* browser_view =
      BrowserView::GetBrowserViewForBrowser(&browser_.get());
  AvatarToolbarButtonInterface* avatar_button =
      browser_view ? browser_view->toolbar_button_provider()
                         ->GetAvatarToolbarButtonInterface()
                   : nullptr;

  // Bail out if `RunWhenVisible()` fell back to a non-avatar container view
  // because the avatar button stayed hidden (e.g., single-profile macOS web
  // apps).
  if (!avatar_button || !IsVisibleAvatarButtonAnchor(anchor)) {
    DVLOG(1) << "Not showing account switching bubble: anchor resolved without "
                "a visible avatar button.";
    abort_with_result(
        signin::AccountSwitchingPromoResult::kNotDisplayedNoAvatarButton);
    return;
  }

  // `RunWhenVisible()` can resolve asynchronously while an overflowed avatar
  // button pops out. Re-verify `IdentityManager` state (matching
  // `AccountSwitchingBubbleDelegate`'s `IdentityManager::Observer` checks)
  // before creating the bubble so stale promos are not shown after an account
  // signs out, grants Sync consent, loses its refresh token, or enters a
  // persistent auth error.
  const AccountInfo& primary_account = bubble_data.primary_account;
  const AccountInfo& target_account = bubble_data.target_account;
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(GetProfile());
  if (!identity_manager ||
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSync) ||
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin) !=
          primary_account.GetAccountId() ||
      !HasValidRefreshToken(identity_manager, primary_account.GetAccountId()) ||
      !HasValidRefreshToken(identity_manager, target_account.GetAccountId())) {
    DVLOG(1) << "Not showing account switching bubble: account state changed "
                "while anchor was resolving.";
    abort_with_result(signin::AccountSwitchingPromoResult::kNotDisplayedOther);
    return;
  }

  bubble_widget_ = ::CreateAccountSwitchingBubble(
      *identity_manager, *avatar_button, anchor, std::move(keep_visible),
      bubble_data, std::move(pending_account_switching_bubble_callback_),
      base::BindOnce(&SigninViewController::OnAccountSwitchingBubbleClosed,
                     account_switching_bubble_weak_factory_.GetWeakPtr()));
  bubble_widget_->Show();
  signin::AccountSwitchingManager::RecordPromoShown(*GetProfile()->GetPrefs(),
                                                    primary_account.GetGaiaId(),
                                                    target_account.GetGaiaId());
}

void SigninViewController::OnAccountSwitchingBubbleClosed(
    views::Widget::ClosedReason reason) {
  account_switching_bubble_weak_factory_.InvalidateWeakPtrs();
  OnBubbleClosed(reason);
}

void SigninViewController::ShowAccountSwitchingConfirmationBubble(
    const AccountInfo& previous_account) {
  ToolbarButtonProvider* provider =
      ToolbarButtonProvider::From(&browser_.get());
  AvatarToolbarButtonInterface* avatar_button =
      provider ? provider->GetAvatarToolbarButtonInterface() : nullptr;
  if (!avatar_button ||
      !AvatarToolbarButtonInterface::CanShowForProfile(GetProfile())) {
    signin::RecordAccountSwitchingConfirmationBubbleEvent(
        signin::AccountSwitchingConfirmationBubbleEvent::kNotDisplayed);
    return;
  }

  const CoreAccountInfo primary_account = GetValidPrimaryAccount(
      IdentityManagerFactory::GetForProfile(GetProfile()));
  if (primary_account.IsEmpty()) {
    signin::RecordAccountSwitchingConfirmationBubbleEvent(
        signin::AccountSwitchingConfirmationBubbleEvent::kNotDisplayed);
    return;
  }

  CloseActiveBubbles();
  is_pending_account_switching_confirmation_bubble_ = true;
  // Auto-reset `is_pending_account_switching_confirmation_bubble_` and record
  // `kNotDisplayed` if the avatar button drops the `RunWhenVisible()` callback
  // without running it (e.g., WebUI toolbar teardown while
  // `SigninViewController` stays alive).
  base::ScopedClosureRunner reset_pending(base::BindOnce(
      [](base::WeakPtr<SigninViewController> controller) {
        if (controller) {
          controller->is_pending_account_switching_confirmation_bubble_ = false;
          signin::RecordAccountSwitchingConfirmationBubbleEvent(
              signin::AccountSwitchingConfirmationBubbleEvent::kNotDisplayed);
        }
      },
      account_switching_bubble_weak_factory_.GetWeakPtr()));
  avatar_button->RunWhenVisible(base::BindOnce(
      &SigninViewController::OnAccountSwitchingConfirmationBubbleAnchorResolved,
      account_switching_bubble_weak_factory_.GetWeakPtr(),
      primary_account.account_id, previous_account, std::move(reset_pending)));
}

void SigninViewController::OnAccountSwitchingConfirmationBubbleAnchorResolved(
    const CoreAccountId& expected_account_id,
    AccountInfo previous_account,
    base::ScopedClosureRunner reset_pending,
    views::BubbleAnchor anchor,
    base::ScopedClosureRunner keep_visible) {
  reset_pending.ReplaceClosure(base::NullCallback());
  is_pending_account_switching_confirmation_bubble_ = false;

  ToolbarButtonProvider* provider =
      ToolbarButtonProvider::From(&browser_.get());
  AvatarToolbarButtonInterface* avatar_button =
      provider ? provider->GetAvatarToolbarButtonInterface() : nullptr;

  if (!avatar_button || !IsVisibleAvatarButtonAnchor(anchor)) {
    keep_visible.RunAndReset();
    account_switching_bubble_weak_factory_.InvalidateWeakPtrs();
    signin::RecordAccountSwitchingConfirmationBubbleEvent(
        signin::AccountSwitchingConfirmationBubbleEvent::kNotDisplayed);
    return;
  }

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(GetProfile());
  const CoreAccountInfo primary_account =
      GetValidPrimaryAccount(identity_manager);
  if (primary_account.IsEmpty() ||
      primary_account.account_id != expected_account_id) {
    keep_visible.RunAndReset();
    account_switching_bubble_weak_factory_.InvalidateWeakPtrs();
    signin::RecordAccountSwitchingConfirmationBubbleEvent(
        signin::AccountSwitchingConfirmationBubbleEvent::kNotDisplayed);
    return;
  }

  bubble_widget_ = ::CreateAccountSwitchingConfirmationBubble(
      *GetProfile(), *identity_manager, *avatar_button, anchor,
      std::move(keep_visible), primary_account, previous_account,
      base::BindOnce(&SigninViewController::OnAccountSwitchingBubbleClosed,
                     account_switching_bubble_weak_factory_.GetWeakPtr()));
  bubble_widget_->Show();
}

void SigninViewController::ShowAccountSwitchingSwitchBackConfirmationDialog(
    const CoreAccountInfo& target_account,
    base::OnceClosure on_confirm) {
  if (!browser_->GetWindow()) {
    signin::RecordAccountSwitchingSwitchBackConfirmationDialogEvent(
        signin::AccountSwitchingSwitchBackConfirmationDialogEvent::
            kNotDisplayed);
    return;
  }

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(GetProfile());
  const CoreAccountInfo primary_account =
      GetValidPrimaryAccount(identity_manager);
  if (primary_account.IsEmpty() || target_account.IsEmpty() ||
      target_account.email.empty() ||
      target_account.account_id == primary_account.account_id ||
      !HasValidRefreshToken(identity_manager, target_account.account_id)) {
    signin::RecordAccountSwitchingSwitchBackConfirmationDialogEvent(
        signin::AccountSwitchingSwitchBackConfirmationDialogEvent::
            kNotDisplayed);
    return;
  }

  CloseModalSignin();
  dialog_ = ::CreateAccountSwitchingSwitchBackConfirmationDialog(
      browser_.get(), *identity_manager, primary_account, target_account,
      GetMostRecentRemoteChromeDeviceFormFactor(GetProfile()),
      std::move(on_confirm), GetOnModalDialogClosedCallback());
}

std::unique_ptr<ScopedWebSigninInterceptionBubbleHandle>
SigninViewController::ShowSigninInterceptionBubble(
    const WebSigninInterceptor::Delegate::BubbleParameters& bubble_parameters,
    base::OnceCallback<void(SigninInterceptionResult)> callback) {
  CloseActiveBubbles();
  RequestInterceptionBubble(bubble_parameters, std::move(callback));
  return std::make_unique<ScopedInterceptBubbleHandle>(
      base::BindOnce(&SigninViewController::CloseInterceptBubble,
                     intercept_bubble_weak_factory_.GetWeakPtr()));
}

void SigninViewController::ShowChromeSigninBubble(
    const AccountInfo& account,
    signin_metrics::AccessPoint access_point) {
  CloseActiveBubbles();

  std::optional<signin::AccountPreviewDataService::AccountPreviewPreference>
      account_preview_preference;
  if (signin::AccountPreviewDataService* account_preview_data_service =
          AccountPreviewDataServiceFactory::GetForProfile(GetProfile())) {
    if (std::optional<
            signin::AccountPreviewDataService::AccountPreviewPreference>
            preferred_account =
                account_preview_data_service->GetPreferredAccountForSignin();
        preferred_account.has_value() &&
        preferred_account->gaia_id == account.GetGaiaId()) {
      account_preview_preference = std::move(preferred_account);
    }
  }

  WebSigninInterceptor::Delegate::BubbleParameters bubble_parameters(
      WebSigninInterceptor::SigninInterceptionType::kChromeSigninNonIntercept,
      /*intercepted_account=*/account,
      /*primary_account=*/AccountInfo());
  bubble_parameters.account_preview_preference =
      std::move(account_preview_preference);
  RequestInterceptionBubble(
      bubble_parameters,
      base::BindOnce(&SigninViewController::OnChromeSigninBubbleResult,
                     intercept_bubble_weak_factory_.GetWeakPtr(),
                     account.GetCoreAccountInfo(), access_point));
}

void SigninViewController::RequestInterceptionBubble(
    const WebSigninInterceptor::Delegate::BubbleParameters& bubble_parameters,
    base::OnceCallback<void(SigninInterceptionResult)> callback) {
  CHECK(!intercept_bubble_);
  CHECK(!pending_intercept_bubble_);
  pending_intercept_bubble_ = std::make_unique<PendingInterceptBubble>(
      IdentityManagerFactory::GetForProfile(GetProfile()), bubble_parameters,
      std::move(callback),
      base::BindOnce(
          &SigninViewController::DismissPendingInterceptBubbleForIneligibleUser,
          intercept_bubble_weak_factory_.GetWeakPtr()));
  BrowserView* browser_view =
      BrowserView::GetBrowserViewForBrowser(&browser_.get());
  AvatarToolbarButtonInterface* avatar_button =
      browser_view ? browser_view->toolbar_button_provider()
                         ->GetAvatarToolbarButtonInterface()
                   : nullptr;
  if (!avatar_button) {
    OnInterceptionBubbleAnchorResolved(views::BubbleAnchor(),
                                       base::ScopedClosureRunner());
    return;
  }
  avatar_button->RunWhenVisible(
      base::BindOnce(&SigninViewController::OnInterceptionBubbleAnchorResolved,
                     intercept_bubble_weak_factory_.GetWeakPtr()));
}

void SigninViewController::OnInterceptionBubbleAnchorResolved(
    views::BubbleAnchor anchor,
    base::ScopedClosureRunner keep_visible) {
  CHECK(!intercept_bubble_);
  CHECK(pending_intercept_bubble_);
  std::unique_ptr<PendingInterceptBubble> pending =
      std::move(pending_intercept_bubble_);
  intercept_bubble_ = DiceWebSigninInterceptionBubbleView::CreateBubble(
      &browser_.get(), anchor, pending->bubble_parameters(),
      pending->TakeCallback(), std::move(keep_visible));
}

void SigninViewController::DismissPendingInterceptBubbleForIneligibleUser() {
  CHECK(!intercept_bubble_);
  CHECK(pending_intercept_bubble_);
  intercept_bubble_weak_factory_.InvalidateWeakPtrs();
  std::unique_ptr<PendingInterceptBubble> pending =
      std::move(pending_intercept_bubble_);
  DiceWebSigninInterceptionBubbleView::RecordInterceptionDismissed(
      pending->bubble_parameters(), GetProfile(),
      SigninInterceptionDismissReason::kUserNotEligible);
  pending->TakeCallback().Run(SigninInterceptionResult::kDismissed);
}

void SigninViewController::OnChromeSigninBubbleResult(
    const CoreAccountInfo& account,
    signin_metrics::AccessPoint access_point,
    SigninInterceptionResult result) {
  CloseInterceptBubble();
  if (result == SigninInterceptionResult::kAccepted) {
    signin_ui_util::SignInFromSingleAccountPromo(GetProfile(), account,
                                                 access_point);
  }
}

void SigninViewController::CloseInterceptBubble() {
  // Invalidate callbacks for the current interception bubble session (pending
  // anchor resolution, `OnChromeSigninBubbleResult()`, and handle destruction).
  // Closing a bubble widget is asynchronous: if a Chrome Signin bubble is
  // preempted by a second bubble, `intercept_bubble_` points to the second
  // bubble before the first widget is destroyed, so the first widget's late
  // `kIgnored` callback must not close the second bubble.
  intercept_bubble_weak_factory_.InvalidateWeakPtrs();
  std::unique_ptr<PendingInterceptBubble> pending =
      std::move(pending_intercept_bubble_);
  if (intercept_bubble_) {
    intercept_bubble_->Close();
    intercept_bubble_.reset();
  }
  if (pending) {
    DiceWebSigninInterceptionBubbleView::RecordInterceptionResult(
        pending->bubble_parameters(), GetProfile(),
        SigninInterceptionResult::kIgnored);
    pending->TakeCallback().Run(SigninInterceptionResult::kIgnored);
  }
}

void SigninViewController::CloseActiveBubbles() {
  CloseBubbleSignin();
  CloseInterceptBubble();
}

#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

void SigninViewController::OnBubbleClosed(views::Widget::ClosedReason reason) {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  is_showing_qr_bubble_ = false;
#endif
  if (bubble_widget_) {
    auto widget = std::move(bubble_widget_);
    if (!widget->IsClosed()) {
      widget->Hide();
    }
    base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(
        FROM_HERE, std::move(widget));
  }
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
void SigninViewController::ShowModalHistorySyncOptInDialog(
    bool should_close_modal_dialog,
    HistorySyncOptinHelper::FlowCompletedCallback callback) {
  CloseModalSignin();
  dialog_ = std::make_unique<SigninModalDialogImpl>(
      SigninViewControllerDelegate::CreateSyncHistoryOptInDelegate(
          &browser_.get(), should_close_modal_dialog,
          HistorySyncOptinLaunchContext::kModal, std::move(callback)),
      GetOnModalDialogClosedCallback());
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

void SigninViewController::ShowModalManagedUserNoticeDialog(
    std::unique_ptr<signin::EnterpriseProfileCreationDialogParams>
        create_param) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  CloseModalSignin();
  dialog_ = std::make_unique<SigninModalDialogImpl>(
      SigninViewControllerDelegate::CreateManagedUserNoticeDelegate(
          browser_.get(), std::move(create_param)),
      GetOnModalDialogClosedCallback());
#else
  NOTREACHED() << "Managed user notice dialog modal not supported";
#endif
}

#if !BUILDFLAG(IS_CHROMEOS)
void SigninViewController::ShowModalSigninErrorDialog(
    const SigninUIError& error) {
  // TODO(crbug.com/40225985): Check if the condition should be `!error.IsOk()`.
  if (error.message().empty()) {
    return;
  }
  CloseModalSignin();
  dialog_ = std::make_unique<SigninModalDialogImpl>(
      SigninViewControllerDelegate::CreateSigninErrorDelegate(&browser_.get(),
                                                              error),
      GetOnModalDialogClosedCallback());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

bool SigninViewController::ShowsModalDialog() const {
  return dialog_ != nullptr;
}

bool SigninViewController::ShowsOrHasPendingBubble() const {
  if (bubble_widget_) {
    return true;
  }
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  if (pending_qr_bubble_anchor_ || is_showing_qr_bubble_ ||
      !pending_qr_bubble_closing_callback_.is_null() ||
      !pending_account_switching_bubble_callback_.is_null() ||
      is_pending_account_switching_confirmation_bubble_ ||
      pending_intercept_bubble_ || intercept_bubble_) {
    return true;
  }
#endif
  return false;
}

bool SigninViewController::HasActiveOrPendingSigninUi() const {
  if (ShowsModalDialog() || ShowsOrHasPendingBubble()) {
    return true;
  }
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  if (new_tab_web_contents_observer_) {
    return true;
  }
#endif
  return false;
}

void SigninViewController::CloseModalSignin() {
  if (dialog_) {
    dialog_->CloseModalDialog();
    for (Observer& observer : observer_list_) {
      observer.OnModalSigninDialogClosed();
    }
  }

  CHECK(!dialog_, base::NotFatalUntil::M162);
}

void SigninViewController::CloseBubbleSignin() {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  pending_qr_bubble_anchor_.reset();
  is_showing_qr_bubble_ = false;
  base::OnceClosure closing_callback =
      std::move(pending_qr_bubble_closing_callback_);
  if (flush_closing_qr_bubble_anchor_state_) {
    std::move(flush_closing_qr_bubble_anchor_state_).Run();
  }
  account_switching_bubble_weak_factory_.InvalidateWeakPtrs();
  if (std::exchange(is_pending_account_switching_confirmation_bubble_, false)) {
    signin::RecordAccountSwitchingConfirmationBubbleEvent(
        signin::AccountSwitchingConfirmationBubbleEvent::kNotDisplayed);
  }
  base::OnceCallback<void(signin::AccountSwitchingPromoResult)>
      account_switching_callback =
          std::move(pending_account_switching_bubble_callback_);
#endif
  if (bubble_widget_) {
    // Extract the pointer so bubble_widget_ is nullified immediately.
    auto widget = std::move(bubble_widget_);
    widget->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
    if (!widget->IsClosed()) {
      widget->Hide();
    }
    base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(
        FROM_HERE, std::move(widget));
  }
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  if (closing_callback) {
    std::move(closing_callback).Run();
  }
  if (account_switching_callback) {
    std::move(account_switching_callback)
        .Run(signin::AccountSwitchingPromoResult::kNotDisplayedOther);
  }
#endif
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
void SigninViewController::CloseCrossDeviceSigninQrBubble() {
  if (flush_closing_qr_bubble_anchor_state_) {
    std::move(flush_closing_qr_bubble_anchor_state_).Run();
  }
  if (is_showing_qr_bubble_) {
    CloseBubbleSignin();
  }
}

bool SigninViewController::IsCrossDeviceSigninQrBubbleHovered() const {
  return is_showing_qr_bubble_ && bubble_widget_ &&
         !bubble_widget_->IsClosed() && bubble_widget_->IsVisible() &&
         bubble_widget_->GetRootView() &&
         bubble_widget_->GetRootView()->IsMouseHovered();
}
#endif

bool SigninViewController::IsShowingBubbleWidget(
    const views::Widget* widget) const {
  return widget && bubble_widget_.get() == widget;
}

void SigninViewController::SetModalSigninHeight(int height) {
  if (dialog_) {
    dialog_->ResizeNativeView(height);
  }
}

void SigninViewController::OnModalDialogClosed() {
  dialog_.reset();
}

base::WeakPtr<SigninViewController> SigninViewController::AsWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
void SigninViewController::ShowDiceSigninTab(
    signin_metrics::Reason signin_reason,
    signin_metrics::AccessPoint access_point,
    signin_metrics::PromoAction promo_action,
    const std::string& email_hint,
    const GURL& redirect_url) {
#if DCHECK_IS_ON()
  if (!AccountConsistencyModeManager::IsDiceEnabledForProfile(GetProfile())) {
    // Developers often fall into the trap of not configuring the OAuth client
    // ID and client secret and then attempt to sign in to Chromium, which
    // fail as the account consistency is disabled. Explicitly check that the
    // OAuth client ID are configured when developers attempt to sign in to
    // Chromium.
    DCHECK(google_apis::HasOAuthClientConfigured())
        << "You must configure the OAuth client ID and client secret in order "
           "to sign in to Chromium. See instruction at "
           "https://www.chromium.org/developers/how-tos/api-keys";

    // Account consistency mode does not support signing in to Chrome due to
    // some other unexpected reason. Signing in to Chrome is not supported.
    NOTREACHED()
        << "OAuth client ID and client secret is configured, but "
           "the account consistency mode does not support signing in to "
           "Chromium.";
  }
#endif

  const DiceSigninUrlInfo signin_url_info = GetSigninUrlForDiceSigninTab(
      *IdentityManagerFactory::GetForProfile(GetProfile()),
      {.reason = signin_reason,
       .email_hint = email_hint,
       .redirect_url = redirect_url});
  const GURL& signin_url = signin_url_info.url;

  // Check if there is already a signin-tab open.
  const int dice_tab_index = FindDiceSigninTab(GetTabStripModel(), signin_url);
  if (dice_tab_index != -1) {
    // Extensions are handled earlier: `SigninUiDelegateImplDice` returns early
    // when `HasDiceSigninTabForExtensions()` finds the tab.
    CHECK_NE(access_point, signin_metrics::AccessPoint::kExtensions);
    tab_strip_model_->ActivateTabAt(
        dice_tab_index, TabStripUserGestureDetails(
                            TabStripUserGestureDetails::GestureType::kOther));

    // Update the access point of the signin tab, so that the next signin is
    // recorded from the latest access point.
    DiceTabHelper::FromWebContents(
        tab_strip_model_->GetActiveTab()->GetContents())
        ->SetAccessPoint(access_point);
    // Do not create a new signin tab, because there is already one.
    return;
  }

  base::WeakPtr<content::NavigationHandle> navigation_handle =
      ShowTabOverwritingNTP(&browser_.get(), GetTabStripModel(), signin_url);
  if (!navigation_handle) {
    return;
  }
  content::WebContents* signin_tab_contents =
      navigation_handle->GetWebContents();
  CHECK(signin_tab_contents);

  // Record metrics only when a new signin navigation starts (not when reusing
  // an existing tab or when navigation fails to start).
  if (signin_url_info.reauth_proceed_to_challenge_result) {
    signin::RecordReauthProceedToChallengeResult(
        *signin_url_info.reauth_proceed_to_challenge_result);
  }

  DiceTabHelper::CreateForWebContents(signin_tab_contents);
  DiceTabHelper* tab_helper =
      DiceTabHelper::FromWebContents(signin_tab_contents);

  // Use `redirect_url` and not `continue_url`, so that the `DiceTabHelper` can
  // redirect to chrome:// URLs such as the NTP.
  tab_helper->InitializeSigninFlow(
      signin_url, access_point, signin_reason, promo_action, redirect_url,
      /*record_signin_started_metrics=*/true,
      DiceTabHelper::GetHistorySyncOptinCallbackForBrowser(),
      DiceTabHelper::OnSigninHeaderReceived(),
      DiceTabHelper::GetShowSigninErrorCallbackForBrowser());
}

void SigninViewController::ShowEnableHistorySyncTab(
    signin_metrics::AccessPoint access_point,
    signin_metrics::PromoAction promo_action,
    const std::string& email_hint) {
  const DiceSigninTabParams params = GetEnableHistorySyncTabParams(
      *IdentityManagerFactory::GetForProfile(GetProfile()), email_hint);
  ShowDiceSigninTab(params.reason, access_point, promo_action,
                    params.email_hint, params.redirect_url);
}

void SigninViewController::ShowDiceAddAccountTab(
    signin_metrics::AccessPoint access_point,
    const std::string& email_hint) {
  const DiceSigninTabParams params = GetDiceAddAccountTabParams(
      *IdentityManagerFactory::GetForProfile(GetProfile()), email_hint);
  ShowDiceSigninTab(params.reason, access_point,
                    signin_metrics::PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO,
                    params.email_hint, params.redirect_url);
}

void SigninViewController::ShowGaiaLogoutTab(
    signin_metrics::SourceForRefreshTokenOperation source) {
  // Since the user may be triggering navigation from another UI element such as
  // a menu, ensure the web contents (and therefore the page that is about to be
  // shown) is focused. (See crbug.com/41438063 for motivation.)
  auto* const contents = tab_strip_model_->GetActiveWebContents();
  if (contents) {
    contents->Focus();
  }

  // Pass a continue URL when the Web Signin Intercept bubble is shown, so that
  // the bubble and the app picker do not overlap. If the bubble is not shown,
  // open the app picker in case the user is lost.
  const GURL logout_url =
      GaiaUrls::GetInstance()->LogOutURLWithContinueURL(GURL());

  // Do not use a singleton tab. A new tab should be opened even if there is
  // already a logout tab.
  base::WeakPtr<content::NavigationHandle> navigation_handle =
      ShowTabOverwritingNTP(&browser_.get(), GetTabStripModel(), logout_url);
  if (!navigation_handle) {
    return;
  }

  // Monitor the logout and fallback to local signout if it fails. The
  // LogoutTabHelper deletes itself.
  content::WebContents* logout_tab_contents =
      navigation_handle->GetWebContents();
  CHECK(logout_tab_contents);
  LogoutTabHelper::CreateForWebContents(logout_tab_contents);
}

void SigninViewController::SignoutOrReauthWithPromptWithUnsyncedDataTypes(
    signin_metrics::AccessPoint reauth_access_point,
    signin_metrics::ProfileSignout profile_signout_source,
    signin_metrics::SourceForRefreshTokenOperation token_signout_source,
    absl::flat_hash_map<syncer::DataType, size_t> unsynced_datatypes) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(GetProfile());
  const CoreAccountId primary_account_id =
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  if (primary_account_id.empty()) {
    return;
  }

  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(GetProfile());
  const bool is_bookmarks_limit_exceeded =
      sync_service &&
      sync_service->GetUserActionableError() ==
          syncer::SyncService::UserActionableError::kBookmarksLimitExceeded;

  const bool needs_reauth =
      !identity_manager->HasAccountWithRefreshToken(primary_account_id) ||
      identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
          primary_account_id);
  bool sign_out_immediately = unsynced_datatypes.empty() && needs_reauth &&
                              !is_bookmarks_limit_exceeded;
  const size_t unsynced_data_count =
      std::accumulate(unsynced_datatypes.begin(), unsynced_datatypes.end(), 0,
                      [](size_t current_sum, const auto& pair) {
                        return current_sum + pair.second;
                      });

  if (ShowAccountExtensionsOnSignout(GetProfile())) {
    sign_out_immediately = false;
  }

  SignoutConfirmationCallback callback = base::BindOnce(
      &HandleSignoutConfirmationChoice, browser_->GetWeakPtr(),
      reauth_access_point, profile_signout_source, token_signout_source);

  if (sign_out_immediately) {
    std::move(callback).Run(ChromeSignoutConfirmationChoice::kSignout,
                            /*uninstall_account_extensions_on_signout=*/false);
    return;
  }

  base::UmaHistogramBoolean("Sync.BookmarksLimitExceededOnSignoutPrompt",
                            is_bookmarks_limit_exceeded);

  ChromeSignoutConfirmationPromptVariant prompt_variant =
      GetSignoutConfirmationPromptVariant(
          unsynced_data_count, is_bookmarks_limit_exceeded, needs_reauth);
  auto extended_account_info =
      identity_manager->FindExtendedAccountInfoByAccountId(primary_account_id);
  if (extended_account_info.GetAccountCapabilities()
          .is_subject_to_parental_controls() == signin::Tribool::kTrue) {
    prompt_variant =
        ChromeSignoutConfirmationPromptVariant::kProfileWithParentalControls;
  }

  switch (prompt_variant) {
    case ChromeSignoutConfirmationPromptVariant::kNoUnsyncedData:
    case ChromeSignoutConfirmationPromptVariant::kProfileWithParentalControls:
    case ChromeSignoutConfirmationPromptVariant::kTooManyBookmarks:
      break;
    case ChromeSignoutConfirmationPromptVariant::kUnsyncedData:
      syncer::SyncRecordDataTypeNumUnsyncedEntitiesFromDataCounts(
          syncer::UnsyncedDataRecordingEvent::kOnSignoutConfirmation,
          std::move(unsynced_datatypes));
      break;
    case ChromeSignoutConfirmationPromptVariant::kUnsyncedDataWithReauthButton:
      syncer::SyncRecordDataTypeNumUnsyncedEntitiesFromDataCounts(
          syncer::UnsyncedDataRecordingEvent::
              kOnSignoutConfirmationFromPendingState,
          std::move(unsynced_datatypes));
      break;
  }

  ShowSignoutConfirmationPrompt(prompt_variant, unsynced_data_count,
                                std::move(callback));
}

void SigninViewController::ShowChromeSigninDialogForExtensions(
    const std::u16string& extension_name_for_display,
    base::OnceClosure on_complete,
    const AccountInfo& account_info_for_promos,
    content::WebContents* contents) {
  new_tab_web_contents_observer_.reset();
  if (!contents) {
    std::move(on_complete).Run();
    return;
  }

  // `ok_callback` sets the primary account.
  base::OnceClosure ok_callback = base::BindOnce(
      [](base::WeakPtr<Profile> profile, const CoreAccountId& account_id) {
        if (!profile) {
          return;
        }
        signin::IdentityManager* identity_manager =
            IdentityManagerFactory::GetForProfile(profile.get());
        // TODO(crbug.com/594545055): Auto-dismiss this dialog if a primary
        // account is set while it is open.
        if (identity_manager && !identity_manager->HasPrimaryAccount(
                                    signin::ConsentLevel::kSignin)) {
          identity_manager->GetPrimaryAccountMutator()->SetPrimaryAccount(
              account_id, signin::ConsentLevel::kSignin,
              signin_metrics::AccessPoint::kExtensions);
        }
      },
      profile_->GetWeakPtr(), account_info_for_promos.GetAccountId());

  std::u16string title =
      extension_name_for_display.empty()
          ? l10n_util::GetStringUTF16(
                IDS_EXTENSION_ASKS_IDENTITY_WHILE_SIGNED_IN_WEB_ONLY_TITLE_FALLBACK)
          : l10n_util::GetStringFUTF16(
                IDS_EXTENSION_ASKS_IDENTITY_WHILE_SIGNED_IN_WEB_ONLY_TITLE,
                extension_name_for_display);

  std::u16string continue_as_text =
      base::UTF8ToUTF16(account_info_for_promos.GetGivenName().value_or(
          account_info_for_promos.GetEmail()));
  std::u16string body = l10n_util::GetStringFUTF16(
      IDS_EXTENSION_ASKS_IDENTITY_WHILE_SIGNED_IN_WEB_ONLY_BODY_PART_1,
      base::UTF8ToUTF16(account_info_for_promos.GetEmail()));

  ui::DialogModel::Builder dialog_builder;
  dialog_builder.SetInternalName("ChromeSigninChoiceForExtensionsPrompt")
      .SetTitle(title)
      .AddParagraph((ui::DialogModelLabel(body)))
      .AddParagraph(ui::DialogModelLabel(l10n_util::GetStringUTF16(
          IDS_EXTENSION_ASKS_IDENTITY_WHILE_SIGNED_IN_WEB_ONLY_BODY_PART_2)))
      .AddOkButton(
          base::BindOnce(std::move(ok_callback)),
          ui::DialogModel::Button::Params().SetLabel(l10n_util::GetStringFUTF16(
              IDS_PROFILES_DICE_WEB_ONLY_SIGNIN_BUTTON, continue_as_text)))
      .AddCancelButton(base::DoNothing(),
                       ui::DialogModel::Button::Params().SetLabel(
                           l10n_util::GetStringUTF16(IDS_CANCEL)))
      .SetEnableInputProtection(true)
      .SetDialogDestroyingCallback(std::move(on_complete));

  chrome::ShowTabModal(dialog_builder.Build(), contents);
}

void SigninViewController::ShowSignoutConfirmationPrompt(
    ChromeSignoutConfirmationPromptVariant prompt_variant,
    size_t unsynced_data_count,
    SignoutConfirmationCallback callback) {
  CloseModalSignin();
  dialog_ = std::make_unique<SigninModalDialogImpl>(
      SigninViewControllerDelegate::CreateSignoutConfirmationDelegate(
          &browser_.get(), prompt_variant, unsynced_data_count,
          std::move(callback)),
      GetOnModalDialogClosedCallback());
}

#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

content::WebContents*
SigninViewController::GetModalDialogWebContentsForTesting() {
  CHECK(dialog_, base::NotFatalUntil::M162);
  return dialog_->GetModalDialogWebContentsForTesting();  // IN-TEST
}

SigninModalDialog* SigninViewController::GetModalDialogForTesting() {
  return dialog_.get();
}

base::OnceClosure SigninViewController::GetOnModalDialogClosedCallback() {
  return base::BindOnce(
      &SigninViewController::OnModalDialogClosed,
      base::Unretained(this)  // `base::Unretained()` is safe because
                              // `dialog_` is owned by `this`.
  );
}

Profile* SigninViewController::GetProfile() {
  return &profile_.get();
}

TabStripModel* SigninViewController::GetTabStripModel() {
  return &tab_strip_model_.get();
}
