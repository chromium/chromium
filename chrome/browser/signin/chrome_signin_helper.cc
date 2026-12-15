// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/chrome_signin_helper.h"

#include <algorithm>
#include <memory>
#include <string_view>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/supports_user_data.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/account_consistency_mode_manager.h"
#include "chrome/browser/signin/account_reconcilor_factory.h"
#include "chrome/browser/signin/header_modification_delegate_impl.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_ui_util.h"
#include "chrome/browser/ui/webui/signin/signin_url_utils.h"
#include "components/google/core/common/google_util.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/signin/core/browser/account_reconcilor.h"
#include "components/signin/core/browser/dice_header_helper.h"
#include "components/signin/public/base/account_consistency_method.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_cookie_mutator.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_id.h"
#include "net/http/http_response_headers.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/signin/android/signin_bridge.h"
#include "chrome/browser/signin/android/signin_bridge_factory.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/common/webui_url_constants.h"
#include "ui/android/view_android.h"
#else
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/account_manager/account_manager_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/supervised_user/supervised_user_service_factory.h"
#include "chrome/browser/ui/ash/account_manager/account_manager_dialog_coordinator.h"
#include "chrome/browser/ui/ash/account_manager/account_manager_dialog_coordinator_factory.h"
#include "chrome/browser/ui/browser_window.h"
#include "components/account_manager_core/account_addition_options.h"
#include "components/account_manager_core/account_manager_metrics.h"
#include "components/supervised_user/core/browser/supervised_user_service.h"
#include "components/tabs/public/tab_interface.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/dice_response_handler.h"
#include "chrome/browser/signin/dice_response_handler_factory.h"
#include "chrome/browser/signin/process_dice_header_delegate_impl.h"
#endif

namespace signin {

const void* const kManageAccountsHeaderReceivedUserDataKey =
    &kManageAccountsHeaderReceivedUserDataKey;

const char kChromeMirrorHeaderSource[] = "Chrome";

namespace {

// Key for RequestDestructionObserverUserData.
const void* const kRequestDestructionObserverUserDataKey =
    &kRequestDestructionObserverUserDataKey;

const char kGoogleRemoveLocalAccountResponseHeader[] =
    "Google-Accounts-RemoveLocalAccount";

const char kRemoveLocalAccountObfuscatedIDAttrName[] = "obfuscatedid";

// TODO(droger): Remove this delay when the Dice implementation is finished on
// the server side.
int g_dice_account_reconcilor_blocked_delay_ms = 1000;

#if BUILDFLAG(IS_ANDROID)
std::optional<CoreAccountInfo> FindCoreAccountInfoByEmail(
    const signin::IdentityManager* identity_manager,
    const std::string& email) {
  CHECK(identity_manager);
  for (const CoreAccountInfo& account :
       identity_manager->GetAccountsWithRefreshTokens()) {
    if (gaia::AreEmailsSame(email, account.email)) {
      return account;
    }
  }
  return std::nullopt;
}

// Returns whether the primary account is signed in to the Gaia cookies,
// according to the last known accounts in the cookie jar, which might not be
// fresh.
bool IsPrimaryAccountInCookieJar(
    const signin::IdentityManager* identity_manager) {
  CHECK(identity_manager);
  const signin::AccountsInCookieJarInfo accounts_in_cookie_jar =
      identity_manager->GetAccountsInCookieJar();
  return std::ranges::contains(
      accounts_in_cookie_jar.GetValidSignedInAccounts(),
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin),
      &gaia::ListedAccount::id);
}
#endif

#if BUILDFLAG(ENABLE_DICE_SUPPORT)

// Refcounted wrapper that facilitates creating and deleting a
// AccountReconcilor::Lock.
class AccountReconcilorLockWrapper
    : public base::RefCountedThreadSafe<AccountReconcilorLockWrapper> {
 public:
  explicit AccountReconcilorLockWrapper(
      const content::WebContents::Getter& web_contents_getter) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
    content::WebContents* web_contents = web_contents_getter.Run();
    if (!web_contents)
      return;
    Profile* profile =
        Profile::FromBrowserContext(web_contents->GetBrowserContext());
    AccountReconcilor* account_reconcilor =
        AccountReconcilorFactory::GetForProfile(profile);
    account_reconcilor_lock_ =
        std::make_unique<AccountReconcilor::Lock>(account_reconcilor);
  }

  AccountReconcilorLockWrapper(const AccountReconcilorLockWrapper&) = delete;
  AccountReconcilorLockWrapper& operator=(const AccountReconcilorLockWrapper&) =
      delete;

  void DestroyAfterDelay() {
    // TODO(dcheng): Should ReleaseSoon() support this use case?
    content::GetUIThreadTaskRunner({})->PostDelayedTask(
        FROM_HERE, base::DoNothingWithBoundArgs(base::RetainedRef(this)),
        base::Milliseconds(g_dice_account_reconcilor_blocked_delay_ms));
  }

 private:
  friend class base::RefCountedThreadSafe<AccountReconcilorLockWrapper>;
  ~AccountReconcilorLockWrapper() {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  }

  std::unique_ptr<AccountReconcilor::Lock> account_reconcilor_lock_;
};

// Returns true if the account reconcilor needs be be blocked while a Gaia
// sign-in request is in progress.
//
// The account reconcilor must be blocked on all request that may change the
// Gaia authentication cookies. This includes:
// * Main frame  requests.
// * XHR requests having Gaia URL as referrer.
bool ShouldBlockReconcilorForRequest(ChromeRequestAdapter* request) {
  if (request->IsOutermostMainFrame() &&
      request->GetRequestDestination() ==
          network::mojom::RequestDestination::kDocument) {
    return true;
  }

  return request->IsFetchLikeAPI() &&
         gaia::HasGaiaSchemeHostPort(request->GetReferrer());
}

#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

class RequestDestructionObserverUserData : public base::SupportsUserData::Data {
 public:
  explicit RequestDestructionObserverUserData(base::OnceClosure closure)
      : closure_(std::move(closure)) {}

  RequestDestructionObserverUserData(
      const RequestDestructionObserverUserData&) = delete;
  RequestDestructionObserverUserData& operator=(
      const RequestDestructionObserverUserData&) = delete;

  ~RequestDestructionObserverUserData() override { std::move(closure_).Run(); }

 private:
  base::OnceClosure closure_;
};

// This user data is used as a marker that a Mirror header was found on the
// redirect chain. It does not contain any data, its presence is enough to
// indicate that a header has already be found on the request.
class ManageAccountsHeaderReceivedUserData
    : public base::SupportsUserData::Data {};

#if BUILDFLAG(ENABLE_MIRROR)
bool IsWebContentsForemost(Profile* profile,
                           content::WebContents* web_contents,
                           GAIAServiceType service_type) {
#if BUILDFLAG(IS_CHROMEOS)
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents);
  // Do not do anything if the navigation happened in the "background".
  if (!browser || !browser->GetWindow()->IsActive() ||
      !browser->GetActiveTabInterface() ||
      browser->GetActiveTabInterface()->GetContents() != web_contents) {
    return false;
  }

  // Record the service type.
  base::UmaHistogramEnumeration("AccountManager.ManageAccountsServiceType",
                                service_type);

  // Ignore response to background request from another profile, so dialogs are
  // not displayed in the wrong profile when using ChromeOS multiprofile mode.
  if (profile != ProfileManager::GetActiveUserProfile()) {
    return false;
  }
  return true;
#elif BUILDFLAG(IS_ANDROID)
  TabModel* tab_model = TabModelList::GetTabModelForWebContents(web_contents);
  return tab_model && tab_model->IsActiveModel() &&
         tab_model->GetActiveWebContents() == web_contents;
#else
  return true;  // Neither ChromeOS nor Android, always consider as foremost.
#endif  // BUILDFLAG(IS_CHROMEOS)
}

// Processes the mirror response header on the UI thread. Currently depending
// on the value of |header_value|, it either shows the profile avatar menu, or
// opens an incognito window/tab.
void ProcessMirrorHeader(
    ManageAccountsParams manage_accounts_params,
    const content::WebContents::Getter& web_contents_getter,
    const std::optional<url::Origin>& request_initiator) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  GAIAServiceType service_type = manage_accounts_params.service_type;
  CHECK_NE(GAIA_SERVICE_TYPE_NONE, service_type, base::NotFatalUntil::M162);

  content::WebContents* web_contents = web_contents_getter.Run();
  if (!web_contents)
    return;

  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  DCHECK(AccountConsistencyModeManager::IsMirrorEnabledForProfile(profile))
      << "Gaia should not send the X-Chrome-Manage-Accounts header "
      << "when Mirror is disabled.";

  // Do not allow non-Google origins to open incognito windows.
  // TODO(crbug.com/40064889): Expand this check to all Mirror headers,
  //                          regardless of `service_type`.
  if (service_type == GAIA_SERVICE_TYPE_INCOGNITO) {
    GURL initiator_url =
        request_initiator ? request_initiator->GetURL() : GURL();
    bool is_request_initiated_by_google_domain =
        IsGoogleDomainUrl(initiator_url, google_util::ALLOW_SUBDOMAIN,
                          google_util::ALLOW_NON_STANDARD_PORTS) ||
        IsYoutubeDomainUrl(initiator_url, google_util::ALLOW_SUBDOMAIN,
                           google_util::ALLOW_NON_STANDARD_PORTS);
    base::UmaHistogramBoolean(
        "Signin.ProcessMirrorHeaders.AllowedFromInitiator.GoIncognito",
        is_request_initiated_by_google_domain);
    if (!is_request_initiated_by_google_domain) {
      VLOG(1) << "Mirror header with GAIA_SERVICE_TYPE_INCOGNITO from "
              << "untrusted domain (" << initiator_url << "), ignoring";
      return;
    }
  }

  AccountReconcilor* account_reconcilor =
      AccountReconcilorFactory::GetForProfile(profile);
  account_reconcilor->OnReceivedManageAccountsResponse(service_type);

  signin_metrics::LogAccountReconcilorStateOnGaiaResponse(
      account_reconcilor->GetState());

  if (!IsWebContentsForemost(profile, web_contents, service_type)) {
    // Don't show any UIs if the header is received in background.
    return;
  }

  // At this point, all the early-returns have been passed, and the header is
  // actually going to be handled. So record it as such.
  base::UmaHistogramEnumeration("Signin.ManageAccountsResponse.ServiceType",
                                service_type);

#if BUILDFLAG(IS_CHROMEOS)
  // The only allowed operations are:
  // 1. Going Incognito.
  // 2. Displaying a reauthentication window: Enterprise GSuite Accounts could
  //    have been forced through an online in-browser sign-in for sensitive
  //    webpages, thereby decreasing their session validity. After their session
  //    expires, they will receive a "Mirror" re-authentication request for all
  //    Google web properties. Another case when this can be triggered is
  //    https://crbug.com/40102460.
  // 3. Displaying an account addition window: when user clicks "Add another
  //    account" in One Google Bar.
  // 4. Displaying the Account Manager for managing accounts.

  // 1. Going incognito.
  if (service_type == GAIA_SERVICE_TYPE_INCOGNITO) {
    chrome::NewIncognitoWindow(profile);
    return;
  }

  // 2. Displaying a reauthentication window
  if (!manage_accounts_params.email.empty()) {
    // Do not display the re-authentication dialog if this event was triggered
    // by supervision being enabled for an account.  In this situation, a
    // complete signout is required.
    supervised_user::SupervisedUserService* service =
        supervised_user::SupervisedUserServiceFactory::GetForProfile(profile);
    if (service && service->signout_required_after_supervision_enabled()) {
      return;
    }
    // Child users shouldn't get the re-authentication dialog for primary
    // account. Log out all accounts to re-mint the cookies.
    // (See the reason below.)
    signin::IdentityManager* const identity_manager =
        IdentityManagerFactory::GetForProfile(profile);
    CoreAccountInfo primary_account =
        identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
    if (profile->IsChild() &&
        gaia::AreEmailsSame(primary_account.email,
                            manage_accounts_params.email)) {
      identity_manager->GetAccountsCookieMutator()->LogOutAllAccounts(
          gaia::GaiaSource::kChromeOS, base::DoNothing());
      return;
    }

    // Display a re-authentication dialog.
    signin_ui_util::ShowReauthForAccount(
        profile, manage_accounts_params.email,
        signin_metrics::AccessPoint::kWebSignin);
    return;
  }

  // 3. Displaying an account addition window.
  if (service_type == GAIA_SERVICE_TYPE_ADDSESSION) {
    ash::AccountManagerDialogCoordinatorFactory::GetForProfile(profile)
        ->ShowAddAccountDialog(
            account_manager::AccountAdditionSource::kOgbAddAccount,
            {.is_available_in_arc = false,
             .show_arc_availability_picker = false},
            base::DoNothing());
    return;
  }

  // 4. Displaying the Account Manager for managing accounts.
  ash::OpenAccountManagerSettingsForActiveUser();
  return;

#elif BUILDFLAG(IS_ANDROID)
  GURL continue_url = GURL(manage_accounts_params.continue_url.empty()
                               ? chrome::kChromeUINativeNewTabURL
                               : manage_accounts_params.continue_url);
  signin::IdentityManager* const identity_manager =
      IdentityManagerFactory::GetForProfile(profile);

  std::optional<CoreAccountInfo> target_account_info =
      manage_accounts_params.email.empty()
          ? std::nullopt
          : FindCoreAccountInfoByEmail(identity_manager,
                                       manage_accounts_params.email);

  if (manage_accounts_params.show_consistency_promo) {
    SigninBridgeFactory::GetForProfile(profile)
        ->OpenAccountPickerBottomSheetForWebSignin(
            web_contents, continue_url,
            target_account_info
                ? std::make_optional(target_account_info->account_id)
                : std::nullopt);
    return;
  }

  if (service_type == signin::GAIA_SERVICE_TYPE_INCOGNITO) {
    web_contents->OpenURL(
        content::OpenURLParams::CreateBrowserInitiated(
            continue_url, ui::mojom::WindowOpenDisposition::kOffTheRecord,
            ui::PAGE_TRANSITION_AUTO_TOPLEVEL),
        /*navigation_handle_callback=*/{});
    return;
  }

  if (service_type == signin::GAIA_SERVICE_TYPE_ADDSESSION &&
      base::FeatureList::IsEnabled(switches::kSupportWebSigninAddSession)) {
    // Gaia may send ADDSESSION without an email, e.g. when the user taps "Add
    // account" on the web, or when a page requires the user to sign in. If the
    // primary account is in the Gaia cookies, the user most likely wants to add
    // another account, so start the add account flow. Otherwise, handle the
    // header for the primary account (wait for its cookies or reauth it)
    // instead of asking the user to add an account that is already on the
    // device.
    if (manage_accounts_params.email.empty() &&
        identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin) &&
        !IsPrimaryAccountInCookieJar(identity_manager) &&
        base::FeatureList::IsEnabled(
            switches::kAddSessionFallbackToPrimaryAccount)) {
      target_account_info = identity_manager->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
    }

    if (!target_account_info.has_value()) {
      // Target account is not on the device.
      base::UmaHistogramEnumeration(
          "Signin.ProcessMirrorHeaders.Event",
          signin::MirrorHeaderEvent::kAccountNotOnDevice);
      SigninBridgeFactory::GetForProfile(profile)->StartAddAccountFlow(
          TabAndroid::FromWebContents(web_contents),
          manage_accounts_params.email, continue_url, /*extension_name=*/"");
      return;
    }

    // The target account was found on the device, check for a persistent auth
    // error.
    const bool is_target_in_error =
        identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
            target_account_info->account_id);
    // If the target is a healthy secondary account but the primary account is
    // in a persistent auth error, the AccountReconcilor will not mint cookies
    // for the target until the primary account is fixed, so reauth the primary
    // account first. If both accounts are in error, reauth the target account.
    const CoreAccountId primary_account_id =
        identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
    const bool should_reauth_primary =
        base::FeatureList::IsEnabled(
            switches::kAddSessionReauthPrimaryAccountFirst) &&
        !is_target_in_error &&
        identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
            primary_account_id);

    if (is_target_in_error || should_reauth_primary) {
      base::UmaHistogramEnumeration(
          "Signin.ProcessMirrorHeaders.Event",
          should_reauth_primary
              ? signin::MirrorHeaderEvent::kAccountWithPrimaryInPersistentError
              : signin::MirrorHeaderEvent::kAccountInPersistentError);
      const CoreAccountId& account_to_reauth =
          should_reauth_primary ? primary_account_id
                                : target_account_info->account_id;
      SigninBridgeFactory::GetForProfile(profile)->StartUpdateCredentialsFlow(
          TabAndroid::FromWebContents(web_contents), continue_url,
          account_to_reauth, target_account_info->account_id);
      return;
    }

    // If the account is available on the device but is not in error state
    // then we wait for cookies.
    base::UmaHistogramEnumeration(
        "Signin.ProcessMirrorHeaders.Event",
        signin::MirrorHeaderEvent::kAccountRecentlyAdded);
    SigninBridgeFactory::GetForProfile(profile)->WaitForCookiesAndRedirect(
        TabAndroid::FromWebContents(web_contents), continue_url,
        target_account_info->account_id);
    return;
  }

  auto* window = web_contents->GetNativeView()->GetWindowAndroid();
  if (!window) {
    return;
  }
  signin_metrics::LogAccountReconcilorStateOnGaiaResponse(
      account_reconcilor->GetState());
  SigninBridgeFactory::GetForProfile(profile)->OpenAccountManagementScreen(
      window, service_type);
#endif  // BUILDFLAG(IS_CHROMEOS)
}
#endif  // BUILDFLAG(ENABLE_MIRROR)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)

void ProcessDiceHeader(
    DiceResponseParams dice_params,
    const content::WebContents::Getter& web_contents_getter) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  content::WebContents* web_contents = web_contents_getter.Run();
  if (!web_contents)
    return;

  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  CHECK(!profile->IsOffTheRecord(), base::NotFatalUntil::M162);

  // Ignore Dice response headers if Dice is not enabled.
  if (!AccountConsistencyModeManager::IsDiceEnabledForProfile(profile))
    return;

  DiceResponseHandler* dice_response_handler =
      DiceResponseHandlerFactory::GetForProfile(profile);
  dice_response_handler->ProcessDiceHeader(
      std::move(dice_params),
      ProcessDiceHeaderDelegateImpl::Create(web_contents));
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_MIRROR)
// Looks for the X-Chrome-Manage-Accounts response header, and if found,
// tries to show the avatar bubble in the browser identified by the
// child/route id. Must be called on IO thread.
void ProcessMirrorResponseHeaderIfExists(ResponseAdapter* response,
                                         bool is_off_the_record) {
  CHECK(gaia::HasGaiaSchemeHostPort(response->GetUrl()));

  if (!response->IsOutermostMainFrame())
    return;

  const net::HttpResponseHeaders* response_headers = response->GetHeaders();
  if (!response_headers)
    return;

  std::optional<std::string> header_value =
      response_headers->GetNormalizedHeader(kChromeManageAccountsHeader);
  if (!header_value) {
    return;
  }

  if (is_off_the_record) {
    NOTREACHED() << "Gaia should not send the X-Chrome-Manage-Accounts header "
                    "in incognito.";
  }

  ManageAccountsParams params = BuildManageAccountsParams(*header_value);
  // If the request does not have a response header or if the header contains
  // garbage, then |service_type| is set to |GAIA_SERVICE_TYPE_NONE|.
  if (params.service_type == GAIA_SERVICE_TYPE_NONE)
    return;

  // Only process one mirror header per request (multiple headers on the same
  // redirect chain are ignored).
  if (response->GetUserData(kManageAccountsHeaderReceivedUserDataKey)) {
    LOG(ERROR) << "Multiple X-Chrome-Manage-Accounts headers on a redirect "
               << "chain, ignoring";
    return;
  }

  response->SetUserData(
      kManageAccountsHeaderReceivedUserDataKey,
      std::make_unique<ManageAccountsHeaderReceivedUserData>());

  // Post a task even if we are already on the UI thread to avoid making any
  // requests while processing a throttle event.
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(ProcessMirrorHeader, params,
                                response->GetWebContentsGetter(),
                                response->GetRequestInitiator()));
}
#endif

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Returns the histogram suffix for a valid `DiceAction` (`DiceAction::NONE` is
// filtered out by `DiceResponseParams::IsValid()`).
std::string_view GetDiceActionHistogramSuffix(DiceAction action) {
  // LINT.IfChange(GetDiceActionHistogramSuffix)
  switch (action) {
    case DiceAction::SIGNIN:
      return ".Signin";
    case DiceAction::SIGNOUT:
      return ".Signout";
    case DiceAction::ENABLE_SYNC:
      return ".EnableSync";
    case DiceAction::NONE:
      NOTREACHED();
  }
  // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/histograms.xml:DiceResponseHeaderAction)
}

// Returns true if `action` should be ignored when not received for an outermost
// main frame. `DiceAction::NONE` is filtered out by
// `DiceResponseParams::IsValid()`.
bool ShouldIgnoreDiceActionInNonOutermostMainFrame(DiceAction action) {
  switch (action) {
    case DiceAction::SIGNOUT:
      return base::FeatureList::IsEnabled(
          switches::kDiceSignoutResponseHeaderOutermostMainFrameOnly);
    case DiceAction::ENABLE_SYNC:
      return base::FeatureList::IsEnabled(
          switches::kDiceEnableSyncResponseHeaderOutermostMainFrameOnly);
    case DiceAction::SIGNIN:
      // Sign-in headers are intentionally still allowed in subframes.
      return false;
    case DiceAction::NONE:
      NOTREACHED();
  }
}

void ProcessDiceResponseHeaderIfExists(ResponseAdapter* response,
                                       bool is_off_the_record) {
  CHECK(gaia::HasGaiaSchemeHostPort(response->GetUrl()));

  if (is_off_the_record)
    return;

  const net::HttpResponseHeaders* response_headers = response->GetHeaders();
  if (!response_headers)
    return;

  DiceResponseParams params =
      DiceHeaderHelper::CreateDiceResponseParams(response_headers);

  // Strip the Dice response header before returning, even if the action is
  // invalid or ignored below.
  if (response_headers->HasHeader(kDiceResponseHeader)) {
    response->RemoveHeader(kDiceResponseHeader);
  }

  if (!params.IsValid()) {
    return;
  }

  const bool is_outermost_main_frame = response->IsOutermostMainFrame();
  base::UmaHistogramBoolean(
      base::StrCat({"Signin.DiceResponseHeader.IsOutermostMainFrame",
                    GetDiceActionHistogramSuffix(params.user_intention())}),
      is_outermost_main_frame);

  if (!is_outermost_main_frame &&
      ShouldIgnoreDiceActionInNonOutermostMainFrame(params.user_intention())) {
    return;
  }

  // Post a task even if we are already on the UI thread to avoid making any
  // requests while processing a throttle event.
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(ProcessDiceHeader, std::move(params),
                                response->GetWebContentsGetter()));
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

GaiaId ParseGaiaIdFromRemoveLocalAccountResponseHeader(
    const net::HttpResponseHeaders* response_headers) {
  if (!response_headers) {
    return GaiaId();
  }

  std::optional<std::string> header_value =
      response_headers->GetNormalizedHeader(
          kGoogleRemoveLocalAccountResponseHeader);
  if (!header_value) {
    return GaiaId();
  }

  const SigninHeaderHelper::ResponseHeaderDictionary header_dictionary =
      SigninHeaderHelper::ParseAccountConsistencyResponseHeader(*header_value);

  const auto it =
      header_dictionary.find(kRemoveLocalAccountObfuscatedIDAttrName);
  if (it == header_dictionary.end()) {
    return GaiaId();
  }

  // The Gaia ID is wrapped in quotes.
  std::string gaia_id_str;
  base::TrimString(it->second, "\"", &gaia_id_str);
  return GaiaId(gaia_id_str);
}

void ProcessRemoveLocalAccountResponseHeaderIfExists(ResponseAdapter* response,
                                                     bool is_off_the_record) {
  CHECK(gaia::HasGaiaSchemeHostPort(response->GetUrl()));

  if (is_off_the_record)
    return;

  const GaiaId gaia_id =
      ParseGaiaIdFromRemoveLocalAccountResponseHeader(response->GetHeaders());

  if (gaia_id.empty())
    return;

  content::WebContents* web_contents = response->GetWebContentsGetter().Run();
  // The tab could have just closed. Technically, it would be possible to
  // refactor the code to pass around the profile by other means, but this
  // should be rare enough to be worth supporting.
  if (!web_contents)
    return;

  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  CHECK(!profile->IsOffTheRecord(), base::NotFatalUntil::M162);

  IdentityManagerFactory::GetForProfile(profile)
      ->GetAccountsCookieMutator()
      ->RemoveLoggedOutAccountByGaiaId(gaia_id);
}

}  // namespace

ChromeRequestAdapter::ChromeRequestAdapter(
    const GURL& url,
    const net::HttpRequestHeaders& original_headers,
    net::HttpRequestHeaders* modified_headers,
    std::vector<std::string>* headers_to_remove)
    : RequestAdapter(url,
                     original_headers,
                     modified_headers,
                     headers_to_remove) {}

ChromeRequestAdapter::~ChromeRequestAdapter() = default;

ResponseAdapter::ResponseAdapter() = default;

ResponseAdapter::~ResponseAdapter() = default;

void SetDiceAccountReconcilorBlockDelayForTesting(int delay_ms) {
  g_dice_account_reconcilor_blocked_delay_ms = delay_ms;
}

void FixAccountConsistencyRequestHeader(
    ChromeRequestAdapter* request,
    const GURL& redirect_url,
    bool is_off_the_record,
    int incognito_availability,
    AccountConsistencyMethod account_consistency,
    const GaiaId& primary_account_gaia_id,
    signin::Tribool is_child_account,
#if BUILDFLAG(ENABLE_MIRROR)
    bool is_secondary_account_addition_allowed,
#endif
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    bool is_sync_feature_enabled,
    const std::string& signin_scoped_device_id,
#endif
    content_settings::CookieSettings* cookie_settings) {
  if (is_off_the_record)
    return;  // Account consistency is disabled in incognito.

  // If new url is eligible to have the header, add it, otherwise remove it.

  // Mirror header:
  // The Mirror header may be added on desktop platforms, for integration with
  // Google Drive.
  int profile_mode_mask = PROFILE_MODE_DEFAULT;
  if (incognito_availability ==
      static_cast<int>(policy::IncognitoModeAvailability::kDisabled)) {
    profile_mode_mask |= PROFILE_MODE_INCOGNITO_DISABLED;
  }

#if BUILDFLAG(ENABLE_MIRROR)
  if (!is_secondary_account_addition_allowed) {
    account_consistency = AccountConsistencyMethod::kMirror;
    // Can't add new accounts.
    profile_mode_mask |= PROFILE_MODE_ADD_ACCOUNT_DISABLED;
  }
#endif

  AppendOrRemoveMirrorRequestHeader(
      request, redirect_url, primary_account_gaia_id, is_child_account,
      account_consistency, cookie_settings, profile_mode_mask,
      kChromeMirrorHeaderSource,
      /*force_account_consistency=*/false);

// Dice header:
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  bool dice_header_added = DiceHeaderHelper::AppendOrRemoveDiceRequestHeader(
      request, redirect_url, primary_account_gaia_id, is_sync_feature_enabled,
      account_consistency, signin_scoped_device_id);

  // Block the AccountReconcilor while the Dice requests are in flight. This
  // allows the `DiceResponseHandler` to process the response before the
  // reconcilor starts.
  if (dice_header_added && ShouldBlockReconcilorForRequest(request)) {
    auto lock_wrapper = base::MakeRefCounted<AccountReconcilorLockWrapper>(
        request->GetWebContentsGetter());
    // On destruction of the request |lock_wrapper| will be released.
    request->SetDestructionCallback(base::BindOnce(
        &AccountReconcilorLockWrapper::DestroyAfterDelay, lock_wrapper));
  }
#endif
}

void ProcessAccountConsistencyResponseHeaders(ResponseAdapter* response,
                                              const GURL& redirect_url,
                                              bool is_off_the_record) {
  if (!gaia::HasGaiaSchemeHostPort(response->GetUrl())) {
    return;
  }

#if BUILDFLAG(ENABLE_MIRROR)
  // See if the response contains the X-Chrome-Manage-Accounts header. If so
  // show the profile avatar bubble so that user can complete signin/out
  // action the native UI.
  ProcessMirrorResponseHeaderIfExists(response, is_off_the_record);
#endif

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Process the Dice header: on sign-in, exchange the authorization code for a
  // refresh token, on sign-out just follow the sign-out URL.
  ProcessDiceResponseHeaderIfExists(response, is_off_the_record);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

  ProcessRemoveLocalAccountResponseHeaderIfExists(response, is_off_the_record);
}

GaiaId ParseGaiaIdFromRemoveLocalAccountResponseHeaderForTesting(
    const net::HttpResponseHeaders* response_headers) {
  return ParseGaiaIdFromRemoveLocalAccountResponseHeader(response_headers);
}

}  // namespace signin
