// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/ash/config/ash_web_ui_config_manager.h"

#include <memory>
#include <ranges>
#include <utility>

#include "ash/constants/ash_features.h"
#include "ash/webui/boca_receiver_app_ui/boca_receiver_ui.h"
#include "ash/webui/boca_receiver_app_ui/boca_receiver_untrusted_ui.h"
#include "ash/webui/camera_app_ui/camera_app_ui.h"
#include "ash/webui/color_internals/color_internals_ui.h"
#include "ash/webui/connectivity_diagnostics/connectivity_diagnostics_ui.h"
#include "ash/webui/demo_mode_app_ui/demo_mode_app_untrusted_ui.h"
#include "ash/webui/diagnostics_ui/diagnostics_ui.h"
#include "ash/webui/eche_app_ui/eche_app_ui.h"
#include "ash/webui/eche_app_ui/untrusted_eche_app_ui.h"
#include "ash/webui/file_manager/file_manager_ui.h"
#include "ash/webui/file_manager/file_manager_untrusted_ui.h"
#include "ash/webui/files_internals/files_internals_ui.h"
#include "ash/webui/firmware_update_ui/firmware_update_app_ui.h"
#include "ash/webui/focus_mode/focus_mode_ui.h"
#include "ash/webui/focus_mode/focus_mode_untrusted_ui.h"
#include "ash/webui/graduation/graduation_ui.h"
#include "ash/webui/growth_internals/growth_internals_ui.h"
#include "ash/webui/help_app_ui/help_app_kids_magazine_untrusted_ui.h"
#include "ash/webui/help_app_ui/help_app_ui.h"
#include "ash/webui/mall/mall_ui.h"
#include "ash/webui/media_app_ui/media_app_ui.h"
#include "ash/webui/os_feedback_ui/os_feedback_ui.h"
#include "ash/webui/os_feedback_ui/os_feedback_untrusted_ui.h"
#include "ash/webui/personalization_app/personalization_app_ui.h"
#include "ash/webui/print_management/print_management_ui.h"
#include "ash/webui/sanitize_ui/sanitize_ui.h"
#include "ash/webui/scanner_feedback_ui/scanner_feedback_untrusted_ui.h"
#include "ash/webui/scanning/scanning_ui.h"
#include "ash/webui/shimless_rma/shimless_rma.h"
#include "ash/webui/shortcut_customization_ui/shortcut_customization_app_ui.h"
#include "ash/webui/status_area_internals/status_area_internals_ui.h"
#include "ash/webui/vc_background_ui/vc_background_ui.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_is_test.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "chrome/browser/app_mode/app_mode_utils.h"
#include "chrome/browser/ash/annotator/untrusted_annotator_ui_config.h"
#include "chrome/browser/ash/boca/receiver/receiver_handler_delegate_impl.h"
#include "chrome/browser/ash/diagnostics/system_routine_controller_delegate_impl.h"
#include "chrome/browser/ash/eche_app/eche_app_manager_factory.h"
#include "chrome/browser/ash/login/demo_mode/demo_session.h"
#include "chrome/browser/ash/mall/chrome_mall_ui_delegate.h"
#include "chrome/browser/ash/multidevice_debug/proximity_auth_ui_config.h"
#include "chrome/browser/ash/net/network_health/network_health_manager.h"
#include "chrome/browser/ash/os_feedback/chrome_os_feedback_delegate.h"
#include "chrome/browser/ash/printing/print_management/printing_manager_factory.h"
#include "chrome/browser/ash/sanitize/chrome_sanitize_ui_delegate.h"
#include "chrome/browser/ash/scanning/chrome_scanning_app_delegate.h"
#include "chrome/browser/ash/shimless_rma/chrome_shimless_rma_delegate.h"
#include "chrome/browser/ash/system_web_apps/apps/boca_web_app_config.h"
#include "chrome/browser/ash/system_web_apps/apps/camera_app/camera_app_untrusted_ui_config.h"
#include "chrome/browser/ash/system_web_apps/apps/camera_app/chrome_camera_app_ui_delegate.h"
#include "chrome/browser/ash/system_web_apps/apps/chrome_demo_mode_app_delegate.h"
#include "chrome/browser/ash/system_web_apps/apps/chrome_file_manager_ui_delegate.h"
#include "chrome/browser/ash/system_web_apps/apps/crosh_ui.h"
#include "chrome/browser/ash/system_web_apps/apps/files_internals_ui_delegate.h"
#include "chrome/browser/ash/system_web_apps/apps/help_app/help_app_ui_delegate.h"
#include "chrome/browser/ash/system_web_apps/apps/help_app/help_app_untrusted_ui_config.h"
#include "chrome/browser/ash/system_web_apps/apps/media_app/chrome_media_app_ui_delegate.h"
#include "chrome/browser/ash/system_web_apps/apps/media_app/media_app_guest_ui_config.h"
#include "chrome/browser/ash/system_web_apps/apps/personalization_app/personalization_app_utils.h"
#include "chrome/browser/ash/system_web_apps/apps/projector_app/untrusted_projector_ui_config.h"
#include "chrome/browser/ash/system_web_apps/apps/recorder_app/recorder_app_ui_config.h"
#include "chrome/browser/ash/system_web_apps/apps/terminal_ui.h"
#include "chrome/browser/ash/system_web_apps/apps/vc_background_ui/vc_background_ui_utils.h"
#include "chrome/browser/feedback/feedback_dialog_utils.h"
#include "chrome/browser/ui/ash/holding_space/holding_space_keyed_service.h"
#include "chrome/browser/ui/ash/holding_space/holding_space_keyed_service_factory.h"
#include "chrome/browser/ui/select_file_policy/chrome_select_file_policy.h"
#include "chrome/browser/ui/webui/about/about_ui.h"
#include "chrome/browser/ui/webui/ash/account_manager/account_manager_error_ui.h"
#include "chrome/browser/ui/webui/ash/account_manager/account_migration_welcome_ui.h"
#include "chrome/browser/ui/webui/ash/add_supervision/add_supervision_ui.h"
#include "chrome/browser/ui/webui/ash/app_install/app_install_ui.h"
#include "chrome/browser/ui/webui/ash/arc_overview_tracing/arc_overview_tracing_ui.h"
#include "chrome/browser/ui/webui/ash/arc_power_control/arc_power_control_ui.h"
#include "chrome/browser/ui/webui/ash/bluetooth/bluetooth_pairing_dialog.h"
#include "chrome/browser/ui/webui/ash/cellular_setup/mobile_setup_ui.h"
#include "chrome/browser/ui/webui/ash/cloud_upload/cloud_upload_ui.h"
#include "chrome/browser/ui/webui/ash/config/ash_web_ui_config_manager.h"
#include "chrome/browser/ui/webui/ash/crostini_installer/crostini_installer_ui.h"
#include "chrome/browser/ui/webui/ash/cryptohome/cryptohome_ui.h"
#include "chrome/browser/ui/webui/ash/curtain_ui/remote_maintenance_curtain_ui.h"
#include "chrome/browser/ui/webui/ash/drive_internals/drive_internals_ui.h"
#include "chrome/browser/ui/webui/ash/emoji/emoji_ui.h"
#include "chrome/browser/ui/webui/ash/enterprise_reporting/enterprise_reporting_ui.h"
#include "chrome/browser/ui/webui/ash/extended_updates/extended_updates_ui.h"
#include "chrome/browser/ui/webui/ash/floating_workspace/floating_workspace_ui.h"
#include "chrome/browser/ui/webui/ash/healthd_internals/healthd_internals_ui.h"
#include "chrome/browser/ui/webui/ash/in_session_password_change/password_change_ui.h"
#include "chrome/browser/ui/webui/ash/internet/internet_config_dialog.h"
#include "chrome/browser/ui/webui/ash/internet/internet_detail_dialog.h"
#include "chrome/browser/ui/webui/ash/kerberos/kerberos_in_browser_ui.h"
#include "chrome/browser/ui/webui/ash/launcher_internals/launcher_internals_ui.h"
#include "chrome/browser/ui/webui/ash/lock_screen_reauth/lock_screen_network_ui.h"
#include "chrome/browser/ui/webui/ash/lock_screen_reauth/lock_screen_start_reauth_ui.h"
#include "chrome/browser/ui/webui/ash/login/oobe_ui.h"
#include "chrome/browser/ui/webui/ash/mako/mako_ui.h"
#include "chrome/browser/ui/webui/ash/multidevice_internals/multidevice_internals_ui.h"
#include "chrome/browser/ui/webui/ash/multidevice_setup/multidevice_setup_dialog.h"
#include "chrome/browser/ui/webui/ash/network_ui/network_ui.h"
#include "chrome/browser/ui/webui/ash/notification_tester/notification_tester_ui.h"
#include "chrome/browser/ui/webui/ash/office_fallback/office_fallback_ui.h"
#include "chrome/browser/ui/webui/ash/parent_access/parent_access_ui.h"
#include "chrome/browser/ui/webui/ash/power_ui/power_ui.h"
#include "chrome/browser/ui/webui/ash/sensor_info/sensor_info_ui.h"
#include "chrome/browser/ui/webui/ash/set_time/set_time_ui.h"
#include "chrome/browser/ui/webui/ash/settings/os_settings_ui.h"
#include "chrome/browser/ui/webui/ash/skyvault/local_files_migration_ui.h"
#include "chrome/browser/ui/webui/ash/slow/slow_trace_ui.h"
#include "chrome/browser/ui/webui/ash/slow/slow_ui.h"
#include "chrome/browser/ui/webui/ash/smb_shares/smb_credentials_dialog.h"
#include "chrome/browser/ui/webui/ash/smb_shares/smb_share_dialog.h"
#include "chrome/browser/ui/webui/ash/sys_internals/sys_internals_ui.h"
#include "chrome/browser/ui/webui/chromeos/chrome_url_disabled/chrome_url_disabled_ui.h"
#include "chrome/browser/ui/webui/nearby_internals/nearby_internals_ui.h"
#include "chrome/browser/ui/webui/nearby_share/nearby_share_dialog_ui.h"
#include "chromeos/ash/components/browser_context_helper/annotated_account_id.h"
#include "chromeos/ash/components/install_attributes/install_attributes.h"
#include "chromeos/ash/components/manta/manta_service_provider.h"
#include "chromeos/ash/components/media_device_salt/media_device_salt_service_provider.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "components/services/app_service/public/cpp/app_service_registry.h"
#include "components/user_manager/user_names.h"
#include "content/public/browser/webui_config.h"
#include "content/public/browser/webui_config_map.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "ui/webui/webui_util.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if !defined(OFFICIAL_BUILD)
#include "ash/webui/sample_system_web_app_ui/sample_system_web_app_ui.h"
#include "ash/webui/sample_system_web_app_ui/sample_system_web_app_untrusted_ui.h"
#endif  // !defined(OFFICIAL_BUILD)

namespace content {
class WebUI;
class WebUIController;
}  // namespace content

namespace ash {

namespace {

AshWebUIConfigManager* g_instance = nullptr;

GURL GetURLFromWebUIConfig(content::WebUIConfig& config) {
  return GURL(base::StrCat(
      {config.scheme(), url::kStandardSchemeSeparator, config.host()}));
}

using CreateWebUIControllerFunc = base::RepeatingCallback<std::unique_ptr<
    content::WebUIController>(content::WebUI*, const GURL& url)>;

// Consider the following approaches when registering component
// WebUIConfigs, in order of preference:
//   1. Using a Delegate with MakeComponentConfigWithDelegate,
//   2. Using a custom MakeConfig() method (least preferred, avoid if possible).

template <class Config, class Controller, class Delegate>
std::unique_ptr<content::WebUIConfig> MakeComponentConfigWithDelegate() {
  CreateWebUIControllerFunc create_controller_func = base::BindRepeating(
      [](content::WebUI* web_ui,
         const GURL& url) -> std::unique_ptr<content::WebUIController> {
        auto delegate = std::make_unique<Delegate>(web_ui);
        return std::make_unique<Controller>(web_ui, std::move(delegate));
      });

  return std::make_unique<Config>(create_controller_func);
}

std::unique_ptr<content::WebUIConfig> MakeConnectivityDiagnosticsUIConfig() {
  CreateWebUIControllerFunc create_controller_func = base::BindRepeating(
      [](content::WebUI* web_ui,
         const GURL& url) -> std::unique_ptr<content::WebUIController> {
        return std::make_unique<ConnectivityDiagnosticsUI>(
            web_ui,
            /* BindNetworkDiagnosticsServiceCallback */
            base::BindRepeating(&network_health::NetworkHealthManager::
                                    NetworkDiagnosticsServiceCallback),
            /* BindNetworkHealthServiceCallback */
            base::BindRepeating(&network_health::NetworkHealthManager::
                                    NetworkHealthServiceCallback),
            /* SendFeedbackReportCallback */
            base::BindRepeating(
                &chrome::ShowFeedbackDialogForWebUI,
                chrome::WebUIFeedbackSource::kConnectivityDiagnostics),
            /*show_feedback_button=*/
            !IsRunningInAppMode());
      });

  return std::make_unique<ConnectivityDiagnosticsUIConfig>(
      create_controller_func);
}

std::unique_ptr<content::WebUIConfig> MakeDiagnosticsUIConfig() {
  CreateWebUIControllerFunc create_controller_func = base::BindRepeating(
      [](content::WebUI* web_ui,
         const GURL& url) -> std::unique_ptr<content::WebUIController> {
        HoldingSpaceKeyedService* holding_space_keyed_service =
            HoldingSpaceKeyedServiceFactory::GetInstance()->GetService(
                web_ui->GetWebContents()->GetBrowserContext());
        // This directory stores routine and network event logs for a given
        // |profile|.
        static constexpr base::FilePath::CharType
            kDiagnosticsLogDirectoryName[] = FILE_PATH_LITERAL("diagnostics");
        return std::make_unique<DiagnosticsDialogUI>(
            web_ui,
            base::BindRepeating([](content::WebContents* web_contents)
                                    -> std::unique_ptr<ui::SelectFilePolicy> {
              return std::make_unique<ChromeSelectFilePolicy>(web_contents);
            }),
            holding_space_keyed_service->client(),
            Profile::FromWebUI(web_ui)->GetPath().Append(
                kDiagnosticsLogDirectoryName),
            std::make_unique<
                diagnostics::SystemRoutineControllerDelegateImpl>());
      });

  return std::make_unique<DiagnosticsDialogUIConfig>(create_controller_func);
}

std::unique_ptr<content::WebUIConfig> MakeEcheAppUIConfig() {
  CreateWebUIControllerFunc create_controller_func = base::BindRepeating(
      [](content::WebUI* web_ui,
         const GURL& url) -> std::unique_ptr<content::WebUIController> {
        Profile* profile = Profile::FromWebUI(web_ui);
        eche_app::EcheAppManager* manager =
            eche_app::EcheAppManagerFactory::GetForProfile(profile);
        return std::make_unique<eche_app::EcheAppUI>(web_ui, manager);
      });

  return std::make_unique<eche_app::EcheAppUIConfig>(create_controller_func);
}

// `local_state` must be non-null and must outlive the returned config.
std::unique_ptr<content::WebUIConfig> MakeHelpAppUIConfig(
    PrefService* local_state) {
  CreateWebUIControllerFunc create_controller_func = base::BindRepeating(
      [](PrefService* local_state, content::WebUI* web_ui,
         const GURL& url) -> std::unique_ptr<content::WebUIController> {
        Profile* profile = Profile::FromWebUI(web_ui);

        auto delegate = std::make_unique<ChromeHelpAppUIDelegate>(web_ui);
        return std::make_unique<ash::HelpAppUI>(
            web_ui, std::move(delegate), local_state, profile->GetPrefs());
      },
      base::Unretained(local_state));

  return std::make_unique<HelpAppUIConfig>(create_controller_func);
}

std::unique_ptr<content::WebUIConfig> MakeMediaAppUIConfig() {
  CreateWebUIControllerFunc create_controller_func = base::BindRepeating(
      [](content::WebUI* web_ui,
         const GURL& url) -> std::unique_ptr<content::WebUIController> {
        // In a guest session the media app runs in the off-the-record guest
        // profile, but the AccountId is annotated on the original profile.
        const AccountId& account_id = CHECK_DEREF(AnnotatedAccountId::Get(
            Profile::FromWebUI(web_ui)->GetOriginalProfile()));
        return std::make_unique<MediaAppUI>(
            web_ui,
            std::make_unique<ChromeMediaAppUIDelegate>(
                web_ui, apps::AppServiceRegistry::Get()->Find(account_id)));
      });
  return std::make_unique<MediaAppUIConfig>(create_controller_func);
}

std::unique_ptr<content::WebUIConfig> MakeCameraAppUIConfig() {
  CreateWebUIControllerFunc create_controller_func = base::BindRepeating(
      [](content::WebUI* web_ui,
         const GURL& url) -> std::unique_ptr<content::WebUIController> {
        Profile* profile = Profile::FromWebUI(web_ui);
        const AccountId& account_id =
            CHECK_DEREF(AnnotatedAccountId::Get(profile->GetOriginalProfile()));
        // In a guest session the camera app runs in the off-the-record guest
        // profile, which has no MediaDeviceSaltService: the factory is
        // kOriginalOnly for guest (crbug.com/40257657). Content salts the
        // device IDs the renderer is given from that same browser context and
        // falls back to BrowserContext::UniqueId() when there is no service
        // -- see ChromeContentBrowserClient::GetMediaDeviceIDSalt() -- so
        // CameraAppUI has to translate them back with the same fallback. A
        // service resolved from any other context would use a salt the IDs
        // were never produced with.
        media_device_salt::MediaDeviceSaltService* media_device_salt_service =
            nullptr;
        if (account_id != user_manager::GuestAccountId()) {
          media_device_salt_service =
              MediaDeviceSaltServiceProvider::Get().Find(account_id);
        }
        return std::make_unique<CameraAppUI>(
            web_ui, std::make_unique<ChromeCameraAppUIDelegate>(web_ui),
            media_device_salt_service);
      });

  return std::make_unique<CameraAppUIConfig>(create_controller_func);
}
std::unique_ptr<content::WebUIConfig> MakeDemoModeAppUntrustedUIConfig() {
  auto create_controller_func = base::BindRepeating(
      [](content::WebUI* web_ui,
         const GURL& url) -> std::unique_ptr<content::WebUIController> {
        const AccountId& account_id = CHECK_DEREF(AnnotatedAccountId::Get(
            Profile::FromWebUI(web_ui)->GetOriginalProfile()));
        return std::make_unique<DemoModeAppUntrustedUI>(
            web_ui, DemoSession::Get()->GetDemoAppComponentPath(),
            std::make_unique<ChromeDemoModeAppDelegate>(
                apps::AppServiceRegistry::Get()->Find(account_id)));
      });
  return std::make_unique<DemoModeAppUntrustedUIConfig>(create_controller_func);
}

std::unique_ptr<content::WebUIConfig> MakeBocaReceiverUntrustedUIConfig() {
  auto create_controller_func = base::BindRepeating(
      [](content::WebUI* web_ui,
         const GURL& url) -> std::unique_ptr<content::WebUIController> {
        auto delegate =
            std::make_unique<boca_receiver::ReceiverHandlerDelegateImpl>(
                web_ui);
        return std::make_unique<BocaReceiverUntrustedUI>(web_ui,
                                                         std::move(delegate));
      });

  return std::make_unique<BocaReceiverUntrustedUIConfig>(
      create_controller_func);
}

// `application_locale_storage` must not be null and must outlive the returned
// config.
std::unique_ptr<content::WebUIConfig> MakeOSFeedbackUIConfig(
    const ApplicationLocaleStorage* application_locale_storage) {
  CHECK(application_locale_storage);
  CreateWebUIControllerFunc create_controller_func = base::BindRepeating(
      [](const ApplicationLocaleStorage* application_locale_storage,
         content::WebUI* web_ui,
         const GURL& url) -> std::unique_ptr<content::WebUIController> {
        auto delegate = std::make_unique<ChromeOsFeedbackDelegate>(web_ui);
        return std::make_unique<OSFeedbackUI>(
            web_ui, std::move(delegate),
            std::string(application_locale_storage->GetTag().tag_string()));
      },
      base::Unretained(application_locale_storage));

  return std::make_unique<OSFeedbackUIConfig>(create_controller_func);
}

// `local_state` must be non-null and must outlive the returned config.
std::unique_ptr<content::WebUIConfig> MakeShimlessRMADialogUIConfig(
    PrefService* local_state) {
  CreateWebUIControllerFunc create_controller_func = base::BindRepeating(
      [](PrefService* local_state, content::WebUI* web_ui,
         const GURL& url) -> std::unique_ptr<content::WebUIController> {
        auto delegate =
            std::make_unique<shimless_rma::ChromeShimlessRmaDelegate>(
                local_state);
        return std::make_unique<ShimlessRMADialogUI>(web_ui,
                                                     std::move(delegate));
      },
      base::Unretained(local_state));

  return std::make_unique<ShimlessRMADialogUIConfig>(create_controller_func);
}

}  // namespace

// static
AshWebUIConfigManager* AshWebUIConfigManager::GetInstance() {
  return g_instance;
}

AshWebUIConfigManager::AshWebUIConfigManager(
    PrefService* local_state,
    const ApplicationLocaleStorage* application_locale_storage,
    MetricsServiceGetter metrics_service_getter,
    variations::VariationsService* variations_service,
    policy::BrowserPolicyConnectorAsh* browser_policy_connector_ash,
    scoped_refptr<network::SharedURLLoaderFactory> shared_url_loader_factory)
    : local_state_(CHECK_DEREF(local_state)),
      application_locale_storage_(CHECK_DEREF(application_locale_storage)),
      metrics_service_getter_(std::move(metrics_service_getter)),
      browser_policy_connector_ash_(browser_policy_connector_ash),
      shared_url_loader_factory_(std::move(shared_url_loader_factory)),
      variations_service_(variations_service) {
  CHECK(metrics_service_getter_);
  if (variations_service_) {
    variations_service_observation_.Observe(variations_service_);
  } else {
    CHECK_IS_TEST();
  }
  if (!browser_policy_connector_ash_) {
    CHECK_IS_TEST();
  }
  if (!shared_url_loader_factory_) {
    CHECK_IS_TEST();
  }
  CHECK_EQ(g_instance, nullptr);
  g_instance = this;
}

AshWebUIConfigManager::~AshWebUIConfigManager() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(g_instance, this);
  Unregister();
  g_instance = nullptr;
}

void AshWebUIConfigManager::RegisterWebUIConfigs() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(variations_service_);
  CHECK(browser_policy_connector_ash_);
  CHECK(shared_url_loader_factory_);
  // Add trusted `WebUIConfig`s (chrome://) for Ash ChromeOS to the list here.
  //
  // All `WebUIConfig`s should be registered here, irrespective of whether their
  // `WebUI` is enabled or not. To conditionally enable/disable a WebUI,
  // developers should override `WebUIConfig::IsWebUIEnabled()`.
  //
  // Pass `is_stateful=true` for configs that capture dependencies injected via
  // `AshWebUIConfigManager` so they are unregistered before those dependencies
  // are torn down. `VariationsService` and `MetricsService` are exceptions:
  // both are destroyed in `BrowserProcessImpl::StartTearDown()`, before the
  // unregistration (`VariationsService` is cleared via
  // `OnVariationsServiceDestroyed()`, and `MetricsService` is accessed via
  // `MetricsServiceGetter` until crbug.com/558489113 is resolved).
  AddWebUIConfig(MakeCameraAppUIConfig(), /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<cellular_setup::MobileSetupUIConfig>(
                     &application_locale_storage_.get()),
                 /*is_stateful=*/true);
  AddWebUIConfig(std::make_unique<chromeos::ChromeURLDisabledUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<AccountManagerErrorUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<AccountMigrationWelcomeUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<AddSupervisionUIConfig>(
                     &application_locale_storage_.get()),
                 /*is_stateful=*/true);
  AddWebUIConfig(std::make_unique<app_install::AppInstallDialogUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<ArcOverviewTracingUIConfig>(
                     &application_locale_storage_.get()),
                 /*is_stateful=*/true);
  AddWebUIConfig(std::make_unique<ArcPowerControlUIConfig>(
                     &application_locale_storage_.get()),
                 /*is_stateful=*/true);
  AddWebUIConfig(std::make_unique<BluetoothPairingDialogUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<BocaReceiverUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<cloud_upload::CloudUploadUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<ColorInternalsUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<ConfirmPasswordChangeUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(MakeConnectivityDiagnosticsUIConfig(), /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<CrostiniCreditsUI>(), /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<CrostiniInstallerUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<CryptohomeUIConfig>(), /*is_stateful=*/false);
  AddWebUIConfig(MakeDiagnosticsUIConfig(), /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<DriveInternalsUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(MakeEcheAppUIConfig(), /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<SensorInfoUIConfig>(), /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<EmojiUIConfig>(), /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<extended_updates::ExtendedUpdatesUIConfig>(
                     &local_state_.get()),
                 /*is_stateful=*/true);
  AddWebUIConfig(
      MakeComponentConfigWithDelegate<FilesInternalsUIConfig, FilesInternalsUI,
                                      ChromeFilesInternalsUIDelegate>(),
      /*is_stateful=*/false);
  AddWebUIConfig(
      std::make_unique<file_manager::FileManagerUIConfig>(base::BindRepeating(
          [](const ApplicationLocaleStorage* application_locale_storage,
             const variations::VariationsService* variations_service,
             content::WebUI* web_ui,
             const GURL& url) -> std::unique_ptr<content::WebUIController> {
            return std::make_unique<file_manager::FileManagerUI>(
                CHECK_DEREF(application_locale_storage).GetTag(),
                CHECK_DEREF(variations_service), web_ui,
                std::make_unique<ChromeFileManagerUIDelegate>(web_ui));
          },
          base::Unretained(&application_locale_storage_.get()),
          // Safe because `CreateWebUIController()` is never called after
          // `BrowserProcessImpl::StartTearDown()` destroys
          // `VariationsService`.
          base::Unretained(variations_service_.get()))),
      /*is_stateful=*/true);
  AddWebUIConfig(std::make_unique<FirmwareUpdateAppUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<FocusModeUIConfig>(), /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<graduation::GraduationUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<HealthdInternalsUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(MakeHelpAppUIConfig(&local_state_.get()),
                 /*is_stateful=*/true);
  AddWebUIConfig(std::make_unique<InternetConfigDialogUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<InternetDetailDialogUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<KerberosInBrowserUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<LauncherInternalsUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<LockScreenNetworkUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<LockScreenStartReauthUIConfig>(
                     &local_state_.get(), &application_locale_storage_.get(),
                     browser_policy_connector_ash_.get()),
                 /*is_stateful=*/true);
  AddWebUIConfig(MakeComponentConfigWithDelegate<MallUIConfig, MallUI,
                                                 ChromeMallUIDelegate>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(MakeMediaAppUIConfig(), /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<MultideviceInternalsUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(
      std::make_unique<multidevice_setup::MultiDeviceSetupDialogUIConfig>(),
      /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<NearbyInternalsUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<nearby_share::NearbyShareDialogUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<NetworkUIConfig>(&local_state_.get()),
                 /*is_stateful=*/true);
  AddWebUIConfig(std::make_unique<NotificationTesterUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<office_fallback::OfficeFallbackUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(
      std::make_unique<OobeUIConfig>(
          &local_state_.get(), &application_locale_storage_.get(),
          metrics_service_getter_, browser_policy_connector_ash_.get(),
          shared_url_loader_factory_),
      /*is_stateful=*/true);
  AddWebUIConfig(std::make_unique<OSCreditsUI>(), /*is_stateful=*/false);
  AddWebUIConfig(MakeOSFeedbackUIConfig(&application_locale_storage_.get()),
                 /*is_stateful=*/true);
  AddWebUIConfig(
      std::make_unique<settings::OSSettingsUIConfig>(&local_state_.get()),
      /*is_stateful=*/true);
  AddWebUIConfig(std::make_unique<ParentAccessUIConfig>(
                     &application_locale_storage_.get()),
                 /*is_stateful=*/true);
  AddWebUIConfig(std::make_unique<PasswordChangeUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<reporting::EnterpriseReportingUIConfig>(
                     browser_policy_connector_ash_.get()),
                 /*is_stateful=*/true);
  AddWebUIConfig(
      std::make_unique<personalization_app::PersonalizationAppUIConfig>(
          base::BindRepeating(
              [](PrefService* local_state,
                 const ApplicationLocaleStorage* application_locale_storage,
                 const variations::VariationsService* variations_service,
                 scoped_refptr<network::SharedURLLoaderFactory>
                     shared_url_loader_factory,
                 content::WebUI* web_ui,
                 const GURL& url) -> std::unique_ptr<content::WebUIController> {
                Profile* profile = Profile::FromWebUI(web_ui);
                const AccountId& account_id = CHECK_DEREF(
                    AnnotatedAccountId::Get(profile->GetOriginalProfile()));
                manta::MantaService* manta_service =
                    MantaServiceProvider::Get().Find(account_id);
                return personalization_app::CreatePersonalizationAppUI(
                    local_state, application_locale_storage,
                    CHECK_DEREF(variations_service),
                    std::move(shared_url_loader_factory), web_ui, url,
                    manta_service);
              },
              base::Unretained(&local_state_.get()),
              base::Unretained(&application_locale_storage_.get()),
              // Safe because `CreateWebUIController()` is never called after
              // `BrowserProcessImpl::StartTearDown()` destroys
              // `VariationsService`.
              base::Unretained(variations_service_.get()),
              shared_url_loader_factory_)),
      /*is_stateful=*/true);
  AddWebUIConfig(std::make_unique<PowerUIConfig>(), /*is_stateful=*/false);
  AddWebUIConfig(
      std::make_unique<printing::printing_manager::PrintManagementUIConfig>(
          base::BindRepeating(
              &printing::print_management::PrintingManagerFactory::
                  CreatePrintManagementUIController)),
      /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<multidevice::ProximityAuthUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<RecorderAppUIConfig>(
                     &local_state_.get(), &application_locale_storage_.get(),
                     variations_service_.get()),
                 /*is_stateful=*/true);
  AddWebUIConfig(
      std::make_unique<RemoteMaintenanceCurtainUIConfig>(&local_state_.get()),
      /*is_stateful=*/true);
  AddWebUIConfig(
      MakeComponentConfigWithDelegate<SanitizeDialogUIConfig, SanitizeDialogUI,
                                      ChromeSanitizeUIDelegate>(),
      /*is_stateful=*/false);
  AddWebUIConfig(MakeComponentConfigWithDelegate<ScanningUIConfig, ScanningUI,
                                                 ChromeScanningAppDelegate>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<SetTimeUIConfig>(&local_state_.get()),
                 /*is_stateful=*/true);
  AddWebUIConfig(MakeShimlessRMADialogUIConfig(&local_state_.get()),
                 /*is_stateful=*/true);
  AddWebUIConfig(std::make_unique<ShortcutCustomizationAppUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<SlowTraceControllerConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<SlowUIConfig>(), /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<smb_dialog::SmbCredentialsDialogUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<smb_dialog::SmbShareDialogUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<SysInternalsUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(
      std::make_unique<policy::local_user_files::LocalFilesMigrationUIConfig>(),
      /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<UrgentPasswordExpiryNotificationUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(
      std::make_unique<vc_background_ui::VcBackgroundUIConfig>(
          base::BindRepeating(
              [](const ApplicationLocaleStorage* application_locale_storage,
                 const variations::VariationsService* variations_service,
                 scoped_refptr<network::SharedURLLoaderFactory>
                     shared_url_loader_factory,
                 content::WebUI* web_ui,
                 const GURL& url) -> std::unique_ptr<content::WebUIController> {
                Profile* profile = Profile::FromWebUI(web_ui);
                const AccountId& account_id = CHECK_DEREF(
                    AnnotatedAccountId::Get(profile->GetOriginalProfile()));
                manta::MantaService* manta_service =
                    MantaServiceProvider::Get().Find(account_id);
                return vc_background_ui::CreateVcBackgroundUI(
                    application_locale_storage, CHECK_DEREF(variations_service),
                    std::move(shared_url_loader_factory), web_ui, url,
                    manta_service);
              },
              base::Unretained(&application_locale_storage_.get()),
              // Safe because `CreateWebUIController()` is never called after
              // `BrowserProcessImpl::StartTearDown()` destroys
              // `VariationsService`.
              base::Unretained(variations_service_.get()),
              shared_url_loader_factory_)),
      /*is_stateful=*/true);
  AddWebUIConfig(std::make_unique<GrowthInternalsUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(
      std::make_unique<FloatingWorkspaceUIConfig>(&local_state_.get()),
      /*is_stateful=*/true);
#if !defined(OFFICIAL_BUILD)
  AddWebUIConfig(std::make_unique<SampleSystemWebAppUIConfig>(),
                 /*is_stateful=*/false);
  AddWebUIConfig(std::make_unique<StatusAreaInternalsUIConfig>(),
                 /*is_stateful=*/false);
#endif  // !defined(OFFICIAL_BUILD)
}

void AshWebUIConfigManager::RegisterUntrustedWebUIConfigs() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(variations_service_);
  // Add untrusted `WebUIConfig`s for Ash ChromeOS to the list here.
  //
  // All `WebUIConfig`s should be registered here, irrespective of whether their
  // `WebUI` is enabled or not. To conditionally enable/disable a WebUI,
  // developers should override `WebUIConfig::IsWebUIEnabled()`.
  //
  // Pass `is_stateful=true` for configs that capture dependencies injected via
  // `AshWebUIConfigManager` so they are unregistered before those dependencies
  // are torn down. `VariationsService` is the exception: it is destroyed in
  // `BrowserProcessImpl::StartTearDown()`, before the unregistration, so
  // configs that capture it must observe it and reset their pointer in
  // `OnVariationsServiceDestroyed()`.
  AddUntrustedWebUIConfig(
      std::make_unique<BocaUIConfig>(&application_locale_storage_.get()),
      /*is_stateful=*/true);
  AddUntrustedWebUIConfig(MakeBocaReceiverUntrustedUIConfig(),
                          /*is_stateful=*/false);
  AddUntrustedWebUIConfig(std::make_unique<CroshUIConfig>(),
                          /*is_stateful=*/false);
  AddUntrustedWebUIConfig(std::make_unique<TerminalUIConfig>(),
                          /*is_stateful=*/false);
  AddUntrustedWebUIConfig(
      std::make_unique<eche_app::UntrustedEcheAppUIConfig>(),
      /*is_stateful=*/false);
  AddUntrustedWebUIConfig(
      std::make_unique<MediaAppGuestUIConfig>(
          &application_locale_storage_.get(), variations_service_.get()),
      /*is_stateful=*/true);
  AddUntrustedWebUIConfig(
      std::make_unique<HelpAppUntrustedUIConfig>(
          &application_locale_storage_.get(), variations_service_.get()),
      /*is_stateful=*/true);
  AddUntrustedWebUIConfig(std::make_unique<CameraAppUntrustedUIConfig>(),
                          /*is_stateful=*/false);
  AddUntrustedWebUIConfig(
      std::make_unique<HelpAppKidsMagazineUntrustedUIConfig>(),
      /*is_stateful=*/false);
  AddUntrustedWebUIConfig(std::make_unique<UntrustedProjectorUIConfig>(
                              &application_locale_storage_.get()),
                          /*is_stateful=*/true);
  AddUntrustedWebUIConfig(std::make_unique<UntrustedAnnotatorUIConfig>(),
                          /*is_stateful=*/false);
  AddUntrustedWebUIConfig(
      std::make_unique<file_manager::FileManagerUntrustedUIConfig>(),
      /*is_stateful=*/false);
  AddUntrustedWebUIConfig(
      std::make_unique<feedback::OsFeedbackUntrustedUIConfig>(),
      /*is_stateful=*/false);
  AddUntrustedWebUIConfig(MakeDemoModeAppUntrustedUIConfig(),
                          /*is_stateful=*/false);
  AddUntrustedWebUIConfig(std::make_unique<MakoUntrustedUIConfig>(),
                          /*is_stateful=*/false);
  AddUntrustedWebUIConfig(std::make_unique<FocusModeUntrustedUIConfig>(),
                          /*is_stateful=*/false);
  AddUntrustedWebUIConfig(std::make_unique<ScannerFeedbackUntrustedUIConfig>(),
                          /*is_stateful=*/false);
#if !defined(OFFICIAL_BUILD)
  AddUntrustedWebUIConfig(
      std::make_unique<SampleSystemWebAppUntrustedUIConfig>(),
      /*is_stateful=*/false);
#endif  // !defined(OFFICIAL_BUILD)
}

void AshWebUIConfigManager::OnVariationsServiceDestroyed() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // `VariationsService` is destroyed in `BrowserProcessImpl::StartTearDown()`,
  // before `this` is destroyed in
  // `ChromeBrowserMainPartsAsh::PostMainMessageLoopRun()`.
  variations_service_observation_.Reset();
  variations_service_ = nullptr;
}

void AshWebUIConfigManager::AddWebUIConfig(
    std::unique_ptr<content::WebUIConfig> config,
    bool is_stateful) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(config);
  if (is_stateful) {
    registered_urls_to_unregister_.push_back(GetURLFromWebUIConfig(*config));
  }
  content::WebUIConfigMap::GetInstance().AddWebUIConfig(std::move(config));
}

void AshWebUIConfigManager::AddUntrustedWebUIConfig(
    std::unique_ptr<content::WebUIConfig> config,
    bool is_stateful) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(config);
  if (is_stateful) {
    registered_urls_to_unregister_.push_back(GetURLFromWebUIConfig(*config));
  }
  content::WebUIConfigMap::GetInstance().AddUntrustedWebUIConfig(
      std::move(config));
}

void AshWebUIConfigManager::Unregister() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (const auto& url : std::views::reverse(registered_urls_to_unregister_)) {
    CHECK(content::WebUIConfigMap::GetInstance().RemoveConfig(url));
  }
  registered_urls_to_unregister_.clear();
}

}  // namespace ash
