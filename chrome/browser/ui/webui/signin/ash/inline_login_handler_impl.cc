// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/signin/ash/inline_login_handler_impl.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>

#include "ash/constants/ash_login_pref_names.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/style/dark_light_mode_controller_impl.h"
#include "base/base64.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/uuid.h"
#include "base/values.h"
#include "chrome/browser/ash/account_manager/account_apps_availability.h"
#include "chrome/browser/ash/account_manager/account_apps_availability_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/signin/chrome_device_id_helper.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/ash/account_manager/account_manager_dialog_coordinator.h"
#include "chrome/browser/ui/ash/account_manager/account_manager_dialog_coordinator_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/webui/ash/edu_coexistence/edu_coexistence_state_tracker.h"
#include "chrome/browser/ui/webui/signin/ash/signin_helper.h"
#include "chrome/browser/ui/webui/signin/inline_login_handler.h"
#include "chromeos/ash/components/account_manager/account_manager_factory.h"
#include "chromeos/version/version_loader.h"
#include "components/account_manager_core/account.h"
#include "components/account_manager_core/chromeos/account_manager.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/user_manager/known_user.h"
#include "crypto/sha2.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/gaia_urls.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/chromeos/devicetype_utils.h"
#include "ui/chromeos/resources/grit/ui_chromeos_resources.h"
#include "ui/gfx/image/image_skia_rep.h"

namespace ash {
namespace {

using ::account_manager::AccountManager;

constexpr char kCrosAddAccountFlow[] = "crosAddAccount";
constexpr char kCrosAddAccountEduFlow[] = "crosAddAccountEdu";

// Keep the values in sync with `Account` struct in
// chrome/browser/resources/inline_login/inline_login_browser_proxy.js
constexpr char kAccountKeyId[] = "id";
constexpr char kAccountKeyEmail[] = "email";
constexpr char kAccountKeyFullName[] = "fullName";
constexpr char kAccountKeyImage[] = "image";

// Returns a base64-encoded hash code of "signin_scoped_device_id:gaia_id" for
// secondary accounts, and `signin_scoped_device_id` for the Device / Primary
// Account.
std::string GetAccountDeviceId(const std::string& signin_scoped_device_id,
                               const GaiaId& primary_account_gaia_id,
                               const GaiaId& gaia_id) {
  if (primary_account_gaia_id == gaia_id) {
    return signin_scoped_device_id;
  }

  // A secondary account was added / re-authenticated.
  return base::Base64Encode(crypto::SHA256HashString(signin_scoped_device_id +
                                                     ":" + gaia_id.ToString()));
}

bool IsPrimaryAccountBeingReauthenticated(
    Profile* profile,
    const std::optional<std::string>& email) {
  std::string primary_account_email =
      IdentityManagerFactory::GetForProfile(profile)
          ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
          .email;

  return email && gaia::AreEmailsSame(primary_account_email, *email);
}

std::string GetInlineLoginFlowName(Profile* profile,
                                   const std::optional<std::string>& email) {
  CHECK(profile, base::NotFatalUntil::M162);
  if (profile->IsChild() &&
      !IsPrimaryAccountBeingReauthenticated(profile, email)) {
    // Child user is adding / reauthenticating a secondary account.
    return kCrosAddAccountEduFlow;
  }

  return kCrosAddAccountFlow;
}

const SkBitmap& GetDefaultAccountIcon() {
  gfx::ImageSkia default_icon =
      *ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(
          IDR_LOGIN_DEFAULT_USER);
  return default_icon.GetRepresentation(1.0f).GetBitmap();
}

base::DictValue GaiaAccountToValue(const ::account_manager::Account& account,
                                   const AccountInfo& account_info) {
  CHECK_EQ(account.key.account_type(), account_manager::AccountType::kGaia,
           base::NotFatalUntil::M162);
  CHECK(!account_info.IsEmpty(), base::NotFatalUntil::M162);

  base::DictValue dict;
  dict.Set(kAccountKeyId, account.key.id());
  dict.Set(kAccountKeyEmail, account.raw_email);
  dict.Set(kAccountKeyFullName, account_info.GetFullName().value_or(""));
  dict.Set(kAccountKeyImage, webui::GetBitmapDataUrl(
                                 account_info.GetAvatarImage().has_value()
                                     ? account_info.GetAvatarImage()->AsBitmap()
                                     : GetDefaultAccountIcon()));

  return dict;
}

::account_manager::Account ValueToGaiaAccount(const base::DictValue& dict) {
  const std::string* id = dict.FindString(kAccountKeyId);
  CHECK(id, base::NotFatalUntil::M162);
  const std::string* email = dict.FindString(kAccountKeyEmail);
  CHECK(email, base::NotFatalUntil::M162);
  return ::account_manager::Account{
      ::account_manager::AccountKey{*id, account_manager::AccountType::kGaia},
      *email};
}

std::string GetDeviceId(user_manager::KnownUser& known_user,
                        const AccountId& device_account_id,
                        const std::optional<std::string>& initial_email) {
  if (!initial_email ||
      !gaia::AreEmailsSame(*initial_email, device_account_id.GetUserEmail())) {
    // Return a random GUID for account additions (`!initial_email`) and
    // Secondary Account reauth.
    return base::Uuid::GenerateRandomV4().AsLowercaseString();
  }

  std::string device_id = known_user.GetDeviceId(device_account_id);
  if (device_id.empty()) {
    // This should not happen but we need to handle this gracefully.
    device_id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  }
  return device_id;
}

class EduCoexistenceChildSigninHelper : public SigninHelper {
 public:
  EduCoexistenceChildSigninHelper(
      account_manager::AccountManager* account_manager,
      SigninHelper::AccountUpsertionFinishedCallback
          account_upsertion_finished_callback,
      const base::RepeatingClosure& close_dialog_closure,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      std::unique_ptr<SigninHelper::ArcHelper> arc_helper,
      const GaiaId& gaia_id,
      const std::string& email,
      const std::string& auth_code,
      const std::string& signin_scoped_device_id,
      PrefService* pref_service,
      const content::WebUI* web_ui)
      : SigninHelper(account_manager,
                     std::move(account_upsertion_finished_callback),
                     close_dialog_closure,
                     // EduCoexistenceChildSigninHelper will not be blocked by
                     // policy. Therefore, passing a void callback.
                     /*show_signin_error=*/base::DoNothing(),
                     url_loader_factory,
                     std::move(arc_helper),
                     gaia_id,
                     email,
                     auth_code,
                     signin_scoped_device_id),
        pref_service_(pref_service),
        web_ui_(web_ui),
        account_email_(email) {
    // Account has been authorized i.e. family link user has entered the
    // correct user name and password for their edu accounts. Account hasn't
    // been added into account manager yet.
    EduCoexistenceStateTracker::Get()->OnWebUiStateChanged(
        web_ui_, EduCoexistenceStateTracker::FlowResult::kAccountAuthorized);
  }

  EduCoexistenceChildSigninHelper(const EduCoexistenceChildSigninHelper&) =
      delete;
  EduCoexistenceChildSigninHelper& operator=(
      const EduCoexistenceChildSigninHelper&) = delete;
  ~EduCoexistenceChildSigninHelper() override = default;

 protected:
  // GaiaAuthConsumer overrides.
  void OnClientOAuthSuccess(const ClientOAuthResult& result) override {
    if (!IsIdTokenGaiaIdValid(result)) {
      DVLOG(1) << "EduCoexistenceChildSigninHelper: OAuth ID token Gaia ID "
                  "does not match claimed account.";
      ReportAccountUpsertionFailure(
          account_manager::AccountUpsertionResult::Status::kUnexpectedResponse);
      CloseDialogAndExit();
      return;
    }

    EduCoexistenceStateTracker::Get()->SetEduConsentCallback(
        web_ui_, account_email_,
        base::BindOnce(&EduCoexistenceChildSigninHelper::OnConsentLogged,
                       weak_ptr_factory_.GetWeakPtr(), result.refresh_token));
  }

  void OnConsentLogged(const std::string& refresh_token, bool success) {
    if (success) {
      // The EDU account has been added/re-authenticated. Mark migration to
      // ARC++ as completed.
      pref_service_->SetBoolean(
          ash::prefs::kEduCoexistenceArcMigrationCompleted, true);

      UpsertAccount(refresh_token);
    } else {
      LOG(ERROR) << "Could not log parent consent.";
    }

    // The inline login dialog will be showing an 'account created' screen after
    // this. Therefore, do not close the dialog; simply destruct self.
    Exit();
  }

 private:
  // Unowned pointer to pref service.
  const raw_ptr<PrefService> pref_service_;

  // Unowned pointer to the WebUI through which the account was added.
  const raw_ptr<const content::WebUI> web_ui_;

  // Added account email.
  const std::string account_email_;

  base::WeakPtrFactory<EduCoexistenceChildSigninHelper> weak_ptr_factory_{this};
};

}  // namespace

InlineLoginHandlerImpl::InlineLoginHandlerImpl(
    const base::RepeatingClosure& close_dialog_closure)
    : close_dialog_closure_(close_dialog_closure) {
  show_signin_error_ = base::BindRepeating(
      &InlineLoginHandlerImpl::ShowSigninErrorPage, weak_factory_.GetWeakPtr());
}

InlineLoginHandlerImpl::~InlineLoginHandlerImpl() = default;

// static
void InlineLoginHandlerImpl::RegisterProfilePrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterBooleanPref(prefs::kShouldSkipInlineLoginWelcomePage,
                                false /*default_value*/);
}

void InlineLoginHandlerImpl::RegisterMessages() {
  InlineLoginHandler::RegisterMessages();

  web_ui()->RegisterMessageCallback(
      "showIncognito",
      base::BindRepeating(&InlineLoginHandlerImpl::ShowIncognitoAndCloseDialog,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getAccounts",
      base::BindRepeating(&InlineLoginHandlerImpl::GetAccountsInSession,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getAccountsNotAvailableInArc",
      base::BindRepeating(&InlineLoginHandlerImpl::GetAccountsNotAvailableInArc,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "makeAvailableInArc",
      base::BindRepeating(
          &InlineLoginHandlerImpl::MakeAvailableInArcAndCloseDialog,
          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "skipWelcomePage",
      base::BindRepeating(&InlineLoginHandlerImpl::HandleSkipWelcomePage,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "openGuestWindow",
      base::BindRepeating(
          &InlineLoginHandlerImpl::OpenGuestWindowAndCloseDialog,
          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getDeviceId", base::BindRepeating(&InlineLoginHandlerImpl::GetDeviceId,
                                         base::Unretained(this)));
}

void InlineLoginHandlerImpl::SetExtraInitParams(base::DictValue& params) {
  std::string* email = params.FindString("email");
  if (email && !email->empty()) {
    initial_email_ = *email;
  }
  const GaiaUrls* const gaia_urls = GaiaUrls::GetInstance();
  params.Set("clientId", gaia_urls->oauth2_chrome_client_id());

  const GURL& url = gaia_urls->embedded_setup_chromeos_url();
  params.Set("gaiaPath", url.path().substr(1));

  std::optional<std::string> version = chromeos::version_loader::GetVersion(
      chromeos::version_loader::VERSION_SHORT);
  params.Set("platformVersion", version.value_or("0.0.0.0"));
  params.Set("constrained", "1");
  params.Set("flow", GetInlineLoginFlowName(Profile::FromWebUI(web_ui()),
                                            initial_email_));
  params.Set("dontResizeNonEmbeddedPages", true);
  params.Set("enableGaiaActionButtons", true);
  params.Set("forceDarkMode",
             DarkLightModeControllerImpl::Get()->IsDarkModeEnabled());

  // For in-session login flows, request Gaia to ignore third party SAML IdP SSO
  // redirection policies (and redirect to SAML IdPs by default), otherwise some
  // managed users will not be able to login to Chrome OS at all. Please check
  // https://crbug.com/41471092 and https://crbug.com/41471092#comment21 for
  // more context.
  params.Set("ignoreCrOSIdpSetting", true);
}

void InlineLoginHandlerImpl::CompleteLogin(const CompleteLoginParams& params) {
  CHECK(!params.email.empty()) << "Email cannot be empty";
  CHECK(!params.gaia_id.empty()) << "Gaia id cannot be empty";
  if (params.auth_code.empty()) {
    // Authentication flow may have been completed without Gaia giving us an
    // authorization code. Handle this gracefully.
    // TODO(crbug/343738879): Check if we need to listen on cookie changes -
    // like https://crrev.com/c/1972837
    ShowSigninErrorPage(params.email, /*hosted_domain=*/std::string());
    return;
  }

  Profile* profile = Profile::FromWebUI(web_ui());
  AccountManagerFactory::Get()
      ->GetAccountManager(profile->GetPath().value())
      ->GetAccounts(
          base::BindOnce(&InlineLoginHandlerImpl::OnGetAccountsToCompleteLogin,
                         weak_factory_.GetWeakPtr(), params));
}

void InlineLoginHandlerImpl::HandleDialogClose(const base::ListValue& args) {
  close_dialog_closure_.Run();
}

void InlineLoginHandlerImpl::OnGetAccountsToCompleteLogin(
    const CompleteLoginParams& params,
    const std::vector<::account_manager::Account>& accounts) {
  bool is_new_account = !std::ranges::contains(
      accounts, params.gaia_id.ToString(),
      [](const account_manager::Account& account) { return account.key.id(); });

  std::unique_ptr<SigninHelper::ArcHelper> arc_helper =
      std::make_unique<SigninHelper::ArcHelper>(
          /*is_available_in_arc=*/true, /*is_account_addition=*/is_new_account,
          AccountAppsAvailabilityFactory::GetForProfile(
              Profile::FromWebUI(web_ui())));
  CreateSigninHelper(params, std::move(arc_helper));
}

void InlineLoginHandlerImpl::CreateSigninHelper(
    const CompleteLoginParams& params,
    std::unique_ptr<SigninHelper::ArcHelper> arc_helper) {
  Profile* profile = Profile::FromWebUI(web_ui());

  auto* account_manager = AccountManagerFactory::Get()->GetAccountManager(
      profile->GetPath().value());

  SigninHelper::AccountUpsertionFinishedCallback
      account_upsertion_finished_callback =
          AccountManagerDialogCoordinatorFactory::GetForProfile(profile)
              ->CreateInlineLoginAccountUpsertionFinishedCallback();

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  const CoreAccountInfo primary_account_info =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  const GaiaId primary_account_gaia_id = primary_account_info.gaia;

  CHECK(!params.gaia_id.empty());
  const bool is_secondary_account = params.gaia_id != primary_account_gaia_id;
  if (profile->IsChild() && is_secondary_account) {
    new EduCoexistenceChildSigninHelper(
        account_manager, std::move(account_upsertion_finished_callback),
        close_dialog_closure_, profile->GetURLLoaderFactory(),
        std::move(arc_helper), params.gaia_id, params.email, params.auth_code,
        GetAccountDeviceId(GetSigninScopedDeviceIdForProfile(profile),
                           primary_account_gaia_id, params.gaia_id),
        profile->GetPrefs(), web_ui());

    return;
  }

  // SigninHelper deletes itself after its work is done.
  new SigninHelper(
      account_manager, std::move(account_upsertion_finished_callback),
      close_dialog_closure_, show_signin_error_, profile->GetURLLoaderFactory(),
      std::move(arc_helper), params.gaia_id, params.email, params.auth_code,
      GetAccountDeviceId(GetSigninScopedDeviceIdForProfile(profile),
                         primary_account_gaia_id, params.gaia_id));
}

void InlineLoginHandlerImpl::ShowSigninErrorPage(
    const std::string& email,
    const std::string& hosted_domain) {
  base::DictValue params;
  params.Set("email", email);
  params.Set("hostedDomain", hosted_domain);
  params.Set("deviceType", ui::GetChromeOSDeviceName());
  params.Set("signinBlockedByPolicy", !hosted_domain.empty());

  FireWebUIListener("show-signin-error-page", params);
}

void InlineLoginHandlerImpl::ShowIncognitoAndCloseDialog(
    const base::ListValue& args) {
  chrome::NewIncognitoWindow(Profile::FromWebUI(web_ui()));
  close_dialog_closure_.Run();
}

void InlineLoginHandlerImpl::GetAccountsInSession(const base::ListValue& args) {
  const std::string& callback_id = args[0].GetString();
  Profile* profile = Profile::FromWebUI(web_ui());
  AccountManagerFactory::Get()
      ->GetAccountManager(profile->GetPath().value())
      ->GetAccounts(base::BindOnce(&InlineLoginHandlerImpl::OnGetAccounts,
                                   weak_factory_.GetWeakPtr(), callback_id));
}

void InlineLoginHandlerImpl::OnGetAccounts(
    const std::string& callback_id,
    const std::vector<::account_manager::Account>& accounts) {
  base::ListValue account_emails;
  for (const auto& account : accounts) {
    // Currently, we only support `kGaia` account type. Should a new type be
    // added in the future, consider removing the `CHECK_EQ()` below and
    // handling the new type accordingly.
    CHECK_EQ(account.key.account_type(), account_manager::AccountType::kGaia);

    account_emails.Append(account.raw_email);
  }

  ResolveJavascriptCallback(base::Value(callback_id), account_emails);
}

void InlineLoginHandlerImpl::GetAccountsNotAvailableInArc(
    const base::ListValue& args) {
  AllowJavascript();
  CHECK_EQ(1u, args.size());
  const std::string& callback_id = args[0].GetString();
  Profile* profile = Profile::FromWebUI(web_ui());
  AccountManagerFactory::Get()
      ->GetAccountManager(profile->GetPath().value())
      ->GetAccounts(base::BindOnce(
          &InlineLoginHandlerImpl::ContinueGetAccountsNotAvailableInArc,
          weak_factory_.GetWeakPtr(), callback_id));
}

void InlineLoginHandlerImpl::ContinueGetAccountsNotAvailableInArc(
    const std::string& callback_id,
    const std::vector<::account_manager::Account>& accounts) {
  AccountAppsAvailabilityFactory::GetForProfile(Profile::FromWebUI(web_ui()))
      ->GetAccountsAvailableInArc(base::BindOnce(
          &InlineLoginHandlerImpl::FinishGetAccountsNotAvailableInArc,
          weak_factory_.GetWeakPtr(), callback_id, accounts));
}

void InlineLoginHandlerImpl::FinishGetAccountsNotAvailableInArc(
    const std::string& callback_id,
    const std::vector<::account_manager::Account>& accounts,
    const base::flat_set<account_manager::Account>& arc_accounts) {
  base::ListValue result;
  auto* identity_manager =
      IdentityManagerFactory::GetForProfile(Profile::FromWebUI(web_ui()));
  for (const auto& account : accounts) {
    if (account.key.account_type() != account_manager::AccountType::kGaia) {
      continue;
    }

    if (!arc_accounts.contains(account)) {
      AccountInfo maybe_account_info =
          identity_manager->FindExtendedAccountInfoByGaiaId(
              GaiaId(account.key.id()));
      if (maybe_account_info.IsEmpty()) {
        continue;
      }

      result.Append(GaiaAccountToValue(account, maybe_account_info));
    }
  }
  ResolveJavascriptCallback(base::Value(callback_id), result);
}

void InlineLoginHandlerImpl::MakeAvailableInArcAndCloseDialog(
    const base::ListValue& args) {
  CHECK_EQ(1u, args.size());
  const base::DictValue& dictionary = args.front().GetDict();
  AccountAppsAvailabilityFactory::GetForProfile(Profile::FromWebUI(web_ui()))
      ->SetIsAccountAvailableInArc(ValueToGaiaAccount(dictionary),
                                   /*is_available=*/true);
  close_dialog_closure_.Run();
}

void InlineLoginHandlerImpl::HandleSkipWelcomePage(
    const base::ListValue& args) {
  CHECK(!args.empty());
  const bool skip = args.front().GetBool();
  Profile::FromWebUI(web_ui())->GetPrefs()->SetBoolean(
      prefs::kShouldSkipInlineLoginWelcomePage, skip);
}

void InlineLoginHandlerImpl::OpenGuestWindowAndCloseDialog(
    const base::ListValue& args) {
  NOTREACHED();
}

void InlineLoginHandlerImpl::GetDeviceId(const base::ListValue& args) {
  CHECK_EQ(1u, args.size());
  const std::string& callback_id = args[0].GetString();

  user_manager::KnownUser known_user{g_browser_process->local_state()};
  const AccountId& device_account_id =
      session_manager::SessionManager::Get()->GetPrimarySession()->account_id();
  ResolveJavascriptCallback(
      callback_id,
      ::ash::GetDeviceId(known_user, device_account_id, initial_email_));
}

}  // namespace ash
