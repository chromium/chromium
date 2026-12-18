// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/session/chrome_session_manager.h"

#include <functional>
#include <memory>

#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/constants/ash_switches.h"
#include "ash/metrics/login_unlock_throughput_recorder.h"
#include "ash/shell.h"
#include "ash/webui/shimless_rma/shimless_rma.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/default_clock.h"
#include "chrome/browser/app_mode/app_mode_utils.h"
#include "chrome/browser/ash/account_manager/account_manager_util.h"
#include "chrome/browser/ash/app_list/app_list_client_impl.h"
#include "chrome/browser/ash/app_mode/app_launch_utils.h"
#include "chrome/browser/ash/app_mode/kiosk_controller.h"
#include "chrome/browser/ash/app_mode/kiosk_cryptohome_remover.h"
#include "chrome/browser/ash/login/chrome_restart_request.h"
#include "chrome/browser/ash/login/demo_mode/demo_components.h"
#include "chrome/browser/ash/login/demo_mode/demo_session.h"
#include "chrome/browser/ash/login/enterprise_user_session_metrics.h"
#include "chrome/browser/ash/login/existing_user_controller.h"
#include "chrome/browser/ash/login/login_wizard.h"
#include "chrome/browser/ash/login/session/session_length_limiter.h"
#include "chrome/browser/ash/login/session/session_manager_delegate_impl.h"
#include "chrome/browser/ash/login/session/user_session_initializer.h"
#include "chrome/browser/ash/login/session/user_session_manager.h"
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chrome/browser/ash/profiles/signin_profile_handler.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/ash/login/login_display_host_webui.h"
#include "chrome/browser/ui/webui/ash/login/app_launch_splash_screen_handler.h"
#include "chrome/browser/ui/webui/ash/shimless_rma_dialog/shimless_rma_dialog.h"
#include "chromeos/ash/components/account_manager/account_manager_factory.h"
#include "chromeos/ash/components/cryptohome/cryptohome_parameters.h"
#include "chromeos/ash/components/dbus/rmad/rmad_client.h"
#include "chromeos/ash/components/dbus/session_manager/session_manager_client.h"
#include "chromeos/ash/components/install_attributes/install_attributes.h"
#include "chromeos/ash/components/login/integrity/misconfigured_user_cleaner.h"
#include "chromeos/ash/components/osauth/public/auth_hub.h"
#include "chromeos/ash/components/signin/identity_manager_provider.h"
#include "chromeos/ash/experiences/arc/arc_features.h"
#include "chromeos/ash/experiences/arc/arc_prefs.h"
#include "chromeos/ash/experiences/arc/arc_util.h"
#include "chromeos/ash/experiences/arc/session/arc_vm_data_migration_status.h"
#include "components/account_id/account_id.h"
#include "components/account_manager_core/chromeos/account_manager.h"
#include "components/prefs/pref_service.h"
#include "components/session_manager/core/session.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/accounts_mutator.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/user_manager/common_types.h"
#include "components/user_manager/known_user.h"
#include "components/user_manager/user_manager.h"
#include "components/user_manager/user_names.h"
#include "content/public/common/content_switches.h"
#include "extensions/common/features/feature_session_type.h"
#include "extensions/common/mojom/feature_session_type.mojom.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace ash {

namespace {

void RemoveObsoleteKioskCryptohomes() {
  KioskController::Get().RemoveObsoleteCryptohomes();
}

// Starts kiosk app launch and shows the splash screen.
// `local_state`, `metrics_service`, `application_locale_storage`,
// `browser_policy_connector_ash`, `device_restriction_schedule_controller`,
// `multi_user_sign_in_policy_controller`, `system_clock`, and
// `timezone_resolver_manager` must be non-null and must outlive
// LoginDisplayHostWebUI.
// `shared_url_loader_factory` and `component_manager_ash` must be non-null.
void StartKioskSession(
    PrefService* local_state,
    ::metrics::MetricsService* metrics_service,
    ApplicationLocaleStorage* application_locale_storage,
    scoped_refptr<network::SharedURLLoaderFactory> shared_url_loader_factory,
    policy::BrowserPolicyConnectorAsh* browser_policy_connector_ash,
    scoped_refptr<component_updater::ComponentManagerAsh> component_manager_ash,
    policy::DeviceRestrictionScheduleController*
        device_restriction_schedule_controller,
    const user_manager::MultiUserSignInPolicyController*
        multi_user_sign_in_policy_controller,
    system::SystemClock* system_clock,
    system::TimeZoneResolverManager* timezone_resolver_manager,
    KioskAppId app,
    bool is_auto_launch = false) {
  // Kiosk app launcher starts with login state.
  CHECK_DEREF(session_manager::SessionManager::Get())
      .SetSessionState(session_manager::SessionState::LOGIN_PRIMARY);

  CHECK_DEREF(input_method::InputMethodManager::Get())
      .GetActiveIMEState()
      ->SetInputMethodLoginDefault(/*is_in_oobe_context=*/false);

  // Manages its own lifetime. See ShutdownDisplayHost().
  auto* display_host = new LoginDisplayHostWebUI(
      local_state, metrics_service, application_locale_storage,
      std::move(shared_url_loader_factory), browser_policy_connector_ash,
      std::move(component_manager_ash), device_restriction_schedule_controller,
      multi_user_sign_in_policy_controller, system_clock,
      timezone_resolver_manager);
  display_host->StartKiosk(app, is_auto_launch);

  // Login screen is skipped but 'login-prompt-visible' signal is still needed.
  VLOG(1) << "Kiosk app auto launch >> login-prompt-visible";
  SessionManagerClient::Get()->EmitLoginPromptVisible();
}

// `local_state`, `metrics_service`, `application_locale_storage`,
// `browser_policy_connector_ash`, `device_restriction_schedule_controller`,
// `multi_user_sign_in_policy_controller`, `system_clock`, and
// `timezone_resolver_manager` must be non-null and must outlive
// LoginDisplayHostWebUI.
// `shared_url_loader_factory` and `component_manager_ash` must be non-null.
void StartAutoLaunchKioskSession(
    PrefService* local_state,
    ::metrics::MetricsService* metrics_service,
    ApplicationLocaleStorage* application_locale_storage,
    scoped_refptr<network::SharedURLLoaderFactory> shared_url_loader_factory,
    policy::BrowserPolicyConnectorAsh* browser_policy_connector_ash,
    scoped_refptr<component_updater::ComponentManagerAsh> component_manager_ash,
    policy::DeviceRestrictionScheduleController*
        device_restriction_schedule_controller,
    const user_manager::MultiUserSignInPolicyController*
        multi_user_sign_in_policy_controller,
    system::SystemClock* system_clock,
    system::TimeZoneResolverManager* timezone_resolver_manager) {
  auto app = KioskController::Get().GetAutoLaunchApp();
  CHECK(app.has_value());

  StartKioskSession(
      local_state, metrics_service, application_locale_storage,
      std::move(shared_url_loader_factory), browser_policy_connector_ash,
      std::move(component_manager_ash), device_restriction_schedule_controller,
      multi_user_sign_in_policy_controller, system_clock,
      timezone_resolver_manager, app.value().id(), /*is_auto_launch=*/true);
}

// Starts the login/oobe screen.
// `local_state`, `metrics_service`, `application_locale_storage`,
// `browser_policy_connector_ash`, `device_restriction_schedule_controller`,
// `multi_user_sign_in_policy_controller`, `system_clock`, and
// `timezone_resolver_manager` must be non-null and must outlive the
// LoginDisplayHost created by ShowLoginWizard().
// `shared_url_loader_factory` and `component_manager_ash` must be non-null.
void StartLoginOobeSession(
    PrefService* local_state,
    ::metrics::MetricsService* metrics_service,
    ApplicationLocaleStorage* application_locale_storage,
    scoped_refptr<network::SharedURLLoaderFactory> shared_url_loader_factory,
    policy::BrowserPolicyConnectorAsh* browser_policy_connector_ash,
    scoped_refptr<component_updater::ComponentManagerAsh> component_manager_ash,
    policy::DeviceRestrictionScheduleController*
        device_restriction_schedule_controller,
    const user_manager::MultiUserSignInPolicyController*
        multi_user_sign_in_policy_controller,
    system::SystemClock* system_clock,
    system::TimeZoneResolverManager* timezone_resolver_manager) {
  // State will be defined once out-of-box/login branching is complete.
  ShowLoginWizard(
      local_state, metrics_service, application_locale_storage,
      std::move(shared_url_loader_factory), browser_policy_connector_ash,
      std::move(component_manager_ash), device_restriction_schedule_controller,
      multi_user_sign_in_policy_controller, system_clock,
      timezone_resolver_manager, OOBE_SCREEN_UNKNOWN);

  // Reset reboot after update flag when login screen is shown.
  if (!ash::InstallAttributes::Get()->IsEnterpriseManaged()) {
    local_state->ClearPref(prefs::kRebootAfterUpdate);
  }
}

// Seed the stub user account in the same way as it's done in
// `UserSessionManager::InitProfilePreferences` for regular users.
void UpsertStubUserToAccountManager(const user_manager::User& user,
                                    const base::FilePath& profile_path) {
  // 1. Make sure that the account is present in
  // `account_manager::AccountManager`.
  account_manager::AccountManager* account_manager =
      ash::AccountManagerFactory::Get()->GetAccountManager(
          profile_path.value());

  CHECK(account_manager->IsInitialized(), base::NotFatalUntil::M161);

  const ::account_manager::AccountKey account_key =
      ::account_manager::AccountKey::FromGaiaId(
          user.GetAccountId().GetGaiaId());

  account_manager->UpsertAccount(
      account_key, /*raw_email=*/user.GetDisplayEmail(),
      account_manager::AccountManager::kInvalidToken);

  CHECK(account_manager->IsTokenAvailable(account_key),
        base::NotFatalUntil::M161);

  // 2. Seed it into `IdentityManager`.
  // TODO(hidehiko): Consider to rework on user session management, and
  // inject IdentityManager from callers.
  auto* identity_manager =
      ash::IdentityManagerProvider::Get().Find(user.GetAccountId());
  signin::AccountsMutator* accounts_mutator =
      identity_manager->GetAccountsMutator();
  CoreAccountId account_id = accounts_mutator->SeedAccountInfo(
      user.GetAccountId().GetGaiaId(), user.GetDisplayEmail());

  // 3. Set it as the Primary Account.
  const signin::ConsentLevel consent_level = [&]() {
    if (identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSync) ||
        base::FeatureList::IsEnabled(
            ::switches::kUndoChromeOsUseConsentLevelSignin)) {
      return signin::ConsentLevel::kSync;
    }

    if (identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin) ||
        base::FeatureList::IsEnabled(
            ::switches::kChromeOsUseConsentLevelSigninForNewUsers)) {
      return signin::ConsentLevel::kSignin;
    }

    return signin::ConsentLevel::kSync;
  }();

  identity_manager->GetPrimaryAccountMutator()->SetPrimaryAccount(
      account_id, consent_level,
      signin_metrics::AccessPoint::kAshChromeSessionManager);

  CHECK(identity_manager->HasPrimaryAccount(consent_level));
  CHECK_EQ(identity_manager->GetPrimaryAccountInfo(consent_level).gaia,
           user.GetAccountId().GetGaiaId());

  CHECK_EQ(account_id,
           identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin),
           base::NotFatalUntil::M161);
  VLOG(1) << "Seed IdentityManager for stub account, "
          << "success=" << !account_id.empty();
}

// Starts Chrome with an existing user session. Possible cases:
// 1. Chrome is restarted after crash.
// 2. Chrome is restarted for Guest session.
// 3. Chrome is started in browser_tests skipping the login flow.
// 4. Chrome is started on dev machine i.e. not on Chrome OS device w/o
//    login flow. In that case --login-user=[user_manager::kStubUserEmail] is
//    added. See PreEarlyInitialization().
void StartUserSession(
    scoped_refptr<network::SharedURLLoaderFactory> shared_url_loader_factory,
    user_manager::UserManager* user_manager,
    Profile* user_profile,
    const std::string& login_user_id) {
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();

  bool is_running_test = command_line->HasSwitch(ash::switches::kTestName) ||
                         command_line->HasSwitch(::switches::kTestType);

  if (command_line->HasSwitch(switches::kLoginUser)) {
    // TODO(crbug.com/41467249): There's a lot of code duplication with
    // UserSessionManager::FinalizePrepareProfile, which is (only!) run for
    // regular session starts. This needs to be refactored.

    // This is done in SessionManager::OnProfileCreated during normal login.
    UserSessionManager* user_session_mgr = UserSessionManager::GetInstance();
    const user_manager::User* user = user_manager->GetActiveUser();
    if (!user) {
      // This is possible if crash occurred after profile removal
      // (see crbug.com/40303043 for some more info).
      LOG(ERROR) << "Could not get active user after crash.";
      return;
    }

    auto* demo_session = DemoSession::Get();
    // In demo session, delay starting user session until the demo
    // session resources have been loaded.
    if (demo_session &&
        (!demo_session->components() ||
         !demo_session->components()->resources_component_loaded())) {
      demo_session->EnsureResourcesLoaded(base::BindOnce(
          &StartUserSession, std::move(shared_url_loader_factory), user_manager,
          user_profile, login_user_id));
      LOG(WARNING) << "Delay demo user session start until demo "
                   << "resources are loaded";
      return;
    }

    SigninProfileHandler::Get()->ProfileStartUp(user_profile);

    if (!is_running_test &&
        user->GetAccountId() == user_manager::StubAccountId()) {
      // Add stub user to Account Manager. (But not when running tests: this
      // allows tests to setup appropriate environment)
      InitializeAccountManager(
          std::move(shared_url_loader_factory), user_profile->GetPath(),
          /*initialization_callback=*/
          base::BindOnce(&UpsertStubUserToAccountManager, std::ref(*user),
                         user_profile->GetPath()));
    }

    user_session_mgr->OnUserProfileLoaded(user_profile, user);

    if (user->IsKioskType() &&
        !command_line->HasSwitch(
            ash::switches::kPreventKioskAutolaunchForTesting)) {
      // Kiosk crash recovery starts in LOGIN_PRIMARY state and transitions to
      // ACTIVE in CrashRecoveryLauncher once the kiosk app is launched.
      session_manager::SessionManager::Get()->SetSessionState(
          session_manager::SessionState::LOGIN_PRIMARY);
    } else {
      // This call will set session state to SESSION_STATE_ACTIVE (same one).
      session_manager::SessionManager::Get()->SessionStarted();
    }

    // Now is the good time to retrieve other logged in users for this session.
    // First user has been already marked as logged in and active in
    // PreProfileInit(). Restore sessions for other users in the background.
    user_session_mgr->RestoreActiveSessions();

    // Chrome restart with existing user sessions and the last active user
    // profile is loaded. Notify ash to signal post login work done at this
    // stage for chrome restart.
    ash::Shell::Get()->login_unlock_throughput_recorder()->OnAshRestart();
  }

  if (!is_running_test) {
    // We did not log in (we crashed or are debugging), so we need to
    // restore Sync.
    UserSessionManager::GetInstance()->RestoreAuthenticationSession(
        user_profile);

    UserSessionManager::GetInstance()->StartTetherServiceIfPossible(
        user_profile);

    // There was no authentication, but for the purpose of online sign-in
    // conditions this is the same as offline auth flow.
    UserSessionManager::GetInstance()->EnsureTrackingOfOnlineSignInConditions(
        user_profile, UserContext::AUTH_FLOW_OFFLINE);

    // Associates AppListClient with the current active profile.
    AppListClientImpl::GetInstance()->UpdateProfile();
  }

  if (!user_profile->GetProfilePolicyConnector()->IsManaged()) {
    UserSessionManager::GetInstance()->CheckEolInfo(user_profile);
  }

  UserSessionManager::GetInstance()->ShowNotificationsIfNeeded(user_profile);
  UserSessionManager::GetInstance()->PerformPostBrowserLaunchOOBEActions(
      user_profile);

  // If we have recently restarted in-session after a chrome crash, we need
  // to initialize `AuthHub` in in-session mode.
  // See documentation in `auth_hub.h` for more details.

  if (ash::features::IsAuthPanelUsingAuthHub()) {
    AuthHub::Get()->InitializeForMode(AuthHubMode::kInSession);
  }
}

void LaunchShimlessRma() {
  VLOG(1) << "ChromeSessionManager::LaunchShimlessRma";
  session_manager::SessionManager::Get()->SetSessionState(
      session_manager::SessionState::RMA);

  ShimlessRmaDialog::ShowDialog();
  // Login screen is skipped but 'login-prompt-visible' signal is still
  // needed.
  VLOG(1) << "Shimless RMA app auto launch >> login-prompt-visible";
  SessionManagerClient::Get()->EmitLoginPromptVisible();
}

// The callback invoked when RmadClient determines that RMA is required.
void OnRmaIsRequiredResponse(PrefService& local_state) {
  VLOG(1) << "ChromeSessionManager::OnRmaIsRequiredResponse";
  switch (session_manager::SessionManager::Get()->session_state()) {
    case session_manager::SessionState::UNKNOWN:
      LOG(ERROR) << "OnRmaIsRequiredResponse callback triggered unexpectedly";
      break;
    case session_manager::SessionState::RMA:
      // Already in RMA, do nothing.
      break;
    // Restart Chrome and launch RMA from any session state as the user is
    // expecting to be in RMA.
    case session_manager::SessionState::ACTIVE:
    case session_manager::SessionState::LOCKED:
    case session_manager::SessionState::LOGGED_IN_NOT_ACTIVE:
    case session_manager::SessionState::LOGIN_PRIMARY:
    case session_manager::SessionState::LOGIN_SECONDARY:
    case session_manager::SessionState::OOBE: {
      auto* existing_user_controller =
          ExistingUserController::current_controller();
      if (!existing_user_controller ||
          !existing_user_controller->IsSigninInProgress()) {
        if (existing_user_controller) {
          existing_user_controller->StopAutoLoginTimer();
        }
        // Append the kLaunchRma flag and restart Chrome to force launch RMA.
        const base::CommandLine& browser_command_line =
            *base::CommandLine::ForCurrentProcess();
        base::CommandLine command_line(browser_command_line);
        command_line.AppendSwitch(switches::kLaunchRma);
        RestartChrome(local_state, command_line,
                      RestartChromeReason::kUserless);
        break;
      }
    }
  }
}

// NOTE: This has to be called before profile is initialized - so it is set up
// when extension are loaded during profile initialization.
void InitFeaturesSessionType(const user_manager::User* user) {
  auto* command_line = base::CommandLine::ForCurrentProcess();

  // Tests are allowed to set a session type early in startup. Don't override
  // the session type if it's already set by a test.
  if (extensions::GetCurrentFeatureSessionType() !=
          extensions::mojom::FeatureSessionType::kInitial &&
      command_line->HasSwitch(::switches::kTestType)) {
    return;
  }

  // Kiosk session should be set as part of kiosk user session initialization
  // in normal circumstances (to be able to properly determine whether kiosk
  // was auto-launched); in case of user session restore, feature session
  // type has be set before kiosk app controller takes over, as at that point
  // kiosk app profile would already be initialized - feature session type
  // should be set before that.
  if (user->IsKioskType()) {
    if (command_line->HasSwitch(switches::kLoginUser)) {
      // For kiosk session crash recovery, feature session type has be set
      // before kiosk app controller takes over, as at that point iosk app
      // profile would already be initialized - feature session type
      // should be set before that.
      bool auto_launched = command_line->HasSwitch(switches::kAppAutoLaunched);
      extensions::SetCurrentFeatureSessionType(
          auto_launched
              ? extensions::mojom::FeatureSessionType::kAutolaunchedKiosk
              : extensions::mojom::FeatureSessionType::kKiosk);
    }
    return;
  }

  extensions::SetCurrentFeatureSessionType(
      user->HasGaiaAccount() ? extensions::mojom::FeatureSessionType::kRegular
                             : extensions::mojom::FeatureSessionType::kUnknown);
}

}  // namespace

ChromeSessionManager::ChromeSessionManager(
    PrefService* local_state,
    policy::BrowserPolicyConnectorAsh* browser_policy_connector_ash,
    session_manager::SessionManager* session_manager)
    : local_state_(CHECK_DEREF(local_state)),
      browser_policy_connector_ash_(CHECK_DEREF(browser_policy_connector_ash)),
      session_manager_(CHECK_DEREF(session_manager)),
      oobe_configuration_(std::make_unique<OobeConfiguration>()),
      user_session_initializer_(
          std::make_unique<UserSessionInitializer>(local_state,
                                                   session_manager)) {
  CHECK(session_manager);
  observation_.Observe(session_manager);
}

ChromeSessionManager::~ChromeSessionManager() = default;

// static
void ChromeSessionManager::RegisterPrefs(PrefRegistrySimple* registry) {
  SessionLengthLimiter::RegisterPrefs(registry);
  enterprise_user_session_metrics::RegisterPrefs(registry);
}

void ChromeSessionManager::OnUserManagerCreated(
    user_manager::UserManager* user_manager) {
  CHECK(!user_manager_);
  user_manager_ = user_manager;

  // Record the stored session length for enrolled device.
  if (ash::InstallAttributes::Get()->IsEnterpriseManaged()) {
    enterprise_user_session_metrics::RecordStoredSessionLength(
        local_state_.get());
  }
}

void ChromeSessionManager::Initialize(
    ::metrics::MetricsService* metrics_service,
    ApplicationLocaleStorage* application_locale_storage,
    scoped_refptr<network::SharedURLLoaderFactory> shared_url_loader_factory,
    scoped_refptr<component_updater::ComponentManagerAsh> component_manager_ash,
    policy::DeviceRestrictionScheduleController*
        device_restriction_schedule_controller,
    const user_manager::MultiUserSignInPolicyController*
        multi_user_sign_in_policy_controller,
    system::SystemClock* system_clock,
    system::TimeZoneResolverManager* timezone_resolver_manager,
    const base::CommandLine& parsed_command_line,
    Profile* profile,
    bool is_running_test) {
  CHECK(metrics_service);
  CHECK(application_locale_storage);
  CHECK(shared_url_loader_factory);
  CHECK(component_manager_ash);
  CHECK(device_restriction_schedule_controller);
  CHECK(multi_user_sign_in_policy_controller);
  CHECK(system_clock);
  CHECK(timezone_resolver_manager);

  // If a forced powerwash was triggered and no confirmation from the user is
  // necessary, we trigger the device wipe here before the user can log in again
  // and return immediately because there is no need to show the login screen.
  if (local_state_->GetBoolean(ash::prefs::kForceFactoryReset)) {
    SessionManagerClient::Get()->StartDeviceWipe(base::DoNothing());
    return;
  }

  if (shimless_rma::IsShimlessRmaAllowed()) {
    // If we should be in Shimless RMA, start it and skip the rest of
    // initialization.
    if (shimless_rma::HasLaunchRmaSwitchAndIsAllowed()) {
      LaunchShimlessRma();
      return;
    }

    // If the RMA state is detected later, OnRmaIsRequiredResponse() is invoked
    // to append the kLaunchRma switch and restart Chrome in RMA mode.
    RmadClient::Get()->SetRmaRequiredCallbackForSessionManager(
        base::BindOnce(&OnRmaIsRequiredResponse, std::ref(local_state_.get())));
  } else {
    VLOG(1) << "ChromeSessionManager::Initialize Shimless RMA is not allowed";
  }

  // Tests should be able to tune login manager before showing it. Thus only
  // show login UI (login and out-of-box) in normal (non-testing) mode with
  // --login-manager switch and if test passed --force-login-manager-in-tests.
  bool force_login_screen_in_test =
      parsed_command_line.HasSwitch(switches::kForceLoginManagerInTests);

  const user_manager::CryptohomeId cryptohome_id(
      parsed_command_line.GetSwitchValueASCII(switches::kLoginUser));
  user_manager::KnownUser known_user(&local_state_.get());
  const AccountId login_account_id(
      known_user.GetAccountIdByCryptohomeId(cryptohome_id));

  RemoveObsoleteKioskCryptohomes();

  if (ShouldAutoLaunchKioskApp(parsed_command_line, local_state_.get())) {
    VLOG(1) << "Starting Chrome with kiosk auto launch.";
    StartAutoLaunchKioskSession(
        &local_state_.get(), metrics_service, application_locale_storage,
        std::move(shared_url_loader_factory),
        &browser_policy_connector_ash_.get(), std::move(component_manager_ash),
        device_restriction_schedule_controller,
        multi_user_sign_in_policy_controller, system_clock,
        timezone_resolver_manager);
  } else if (parsed_command_line.HasSwitch(switches::kLoginManager)) {
    oobe_configuration_->CheckConfiguration(
        /*is_device_registered=*/local_state_->GetInteger(
            prefs::kDeviceRegistered) > 0);
    if (is_running_test && !force_login_screen_in_test) {
      return;
    }
    VLOG(1) << "Starting Chrome with login/oobe screen.";
    StartLoginOobeSession(
        &local_state_.get(), metrics_service, application_locale_storage,
        std::move(shared_url_loader_factory),
        &browser_policy_connector_ash_.get(), std::move(component_manager_ash),
        device_restriction_schedule_controller,
        multi_user_sign_in_policy_controller, system_clock,
        timezone_resolver_manager);
  } else {
    VLOG(1) << "Starting Chrome with a user session.";
    StartUserSession(std::move(shared_url_loader_factory), user_manager_,
                     profile, login_account_id.GetUserEmail());
  }
}

void ChromeSessionManager::Shutdown() {
  if (session_length_limiter_ &&
      ash::InstallAttributes::Get()->IsEnterpriseManaged()) {
    // Store session length before tearing down `session_length_limiter_` for
    // enrolled devices so that it can be reported on the next run.
    const base::TimeDelta session_length =
        session_length_limiter_->GetSessionDuration();
    if (!session_length.is_zero()) {
      enterprise_user_session_metrics::StoreSessionLength(
          local_state_.get(), user_manager_->GetActiveUser()->GetType(),
          session_length);
    }
  }
  session_length_limiter_.reset();
}

void ChromeSessionManager::OnSessionCreated(const AccountId& account_id) {
  const auto* primary_session = session_manager_->GetPrimarySession();
  CHECK(primary_session);
  // `SessionLengthLimiter` and `SessionStartTimeTracker` track one device-wide
  // `prefs::kSessionStartTime` from the primary session, so skip secondary
  // sessions (including ones restored after a crash).
  if (primary_session->account_id() != account_id) {
    return;
  }

  InitFeaturesSessionType(user_manager_->FindUser(account_id));

  bool browser_restart =
      base::CommandLine::ForCurrentProcess()->HasSwitch(switches::kLoginUser);

  // Initialize the session length limiter and start it only if
  // session limit is defined by the policy.
  session_length_limiter_ = std::make_unique<SessionLengthLimiter>(
      &local_state_.get(), base::DefaultClock::GetInstance(),
      &session_manager_.get(), browser_restart);
}

}  // namespace ash
