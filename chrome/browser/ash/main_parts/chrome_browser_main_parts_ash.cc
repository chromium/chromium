// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/main_parts/chrome_browser_main_parts_ash.h"

#include <stddef.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "ash/accelerators/modifier_key_combo_recorder.h"
#include "ash/accelerators/rapid_key_sequence_recorder.h"
#include "ash/accelerators/shortcut_input_handler.h"
#include "ash/constants/ash_features.h"
#include "ash/constants/ash_paths.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/constants/ash_switches.h"
#include "ash/keyboard/ui/resources/keyboard_resource_util.h"
#include "ash/public/cpp/event_rewriter_controller.h"
#include "ash/public/cpp/keyboard/keyboard_controller.h"
#include "ash/public/cpp/session/session_controller.h"
#include "ash/shell.h"
#include "ash/system/diagnostics/diagnostics_log_controller.h"
#include "ash/system/pcie_peripheral/pcie_peripheral_notification_controller.h"
#include "ash/system/usb_peripheral/usb_peripheral_notification_controller.h"
#include "ash/webui/camera_app_ui/document_scanner_installer.h"
#include "ash/wm/coral/coral_controller.h"
#include "base/byte_size.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/lazy_instance.h"
#include "base/linux_util.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/path_service.h"
#include "base/process/process.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/system/sys_info.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/timer/elapsed_timer.h"
#include "build/branding_buildflags.h"
#include "build/chromeos_buildflags.h"
#include "build/config/chromebox_for_meetings/buildflags.h"  // PLATFORM_CFM
#include "build/config/cuttlefish/buildflags.h"  // PLATFORM_CUTTLEFISH
#include "build/config/squid/buildflags.h"       // PLATFORM_SQUID
#include "chrome/browser/ash/accessibility/accessibility_event_rewriter_delegate_impl.h"
#include "chrome/browser/ash/accessibility/accessibility_manager.h"
#include "chrome/browser/ash/accessibility/magnification_manager.h"
#include "chrome/browser/ash/ambient/ambient_client_impl.h"
#include "chrome/browser/ash/app_mode/app_launch_utils.h"
#include "chrome/browser/ash/app_mode/kiosk_controller_impl.h"
#include "chrome/browser/ash/app_mode/kiosk_mode_idle_app_name_notification.h"
#include "chrome/browser/ash/arc/session/arc_service_launcher.h"
#include "chrome/browser/ash/audio/audio_survey_handler.h"
#include "chrome/browser/ash/audio/cras_audio_handler_delegate_impl.h"
#include "chrome/browser/ash/bluetooth/bluetooth_log_controller.h"
#include "chrome/browser/ash/boot_times_recorder/boot_times_recorder.h"
#include "chrome/browser/ash/browser_delegate/browser_controller_impl.h"
#include "chrome/browser/ash/browser_delegate/keyed_service_provider/bookmark_model_provider_impl.h"
#include "chrome/browser/ash/browser_delegate/keyed_service_provider/consent_auditor_provider_impl.h"
#include "chrome/browser/ash/browser_delegate/keyed_service_provider/desk_sync_service_provider_impl.h"
#include "chrome/browser/ash/browser_delegate/keyed_service_provider/favicon_service_provider_impl.h"
#include "chrome/browser/ash/browser_delegate/keyed_service_provider/feature_engagement_tracker_provider_impl.h"
#include "chrome/browser/ash/browser_delegate/keyed_service_provider/history_service_provider_impl.h"
#include "chrome/browser/ash/browser_delegate/keyed_service_provider/identity_manager_provider_impl.h"
#include "chrome/browser/ash/browser_delegate/keyed_service_provider/manta_service_provider_impl.h"
#include "chrome/browser/ash/browser_delegate/keyed_service_provider/media_device_salt_service_provider_impl.h"
#include "chrome/browser/ash/browser_delegate/keyed_service_provider/password_reuse_manager_provider_impl.h"
#include "chrome/browser/ash/browser_delegate/keyed_service_provider/supervised_user_service_provider_impl.h"
#include "chrome/browser/ash/browser_delegate/keyed_service_provider/sync_service_provider_impl.h"
#include "chrome/browser/ash/browser_delegate/keyed_service_provider/template_url_service_provider_impl.h"
#include "chrome/browser/ash/browser_delegate/keyed_service_provider/trusted_vault_service_provider_impl.h"
#include "chrome/browser/ash/browser_delegate/keyed_service_provider/wifi_configuration_sync_service_provider_impl.h"
#include "chrome/browser/ash/camera/camera_general_survey_handler.h"
#include "chrome/browser/ash/certs/system_token_cert_db_initializer.h"
#include "chrome/browser/ash/child_accounts/parent_access_code/parent_access_service.h"
#include "chrome/browser/ash/crostini/crostini_unsupported_action_notifier.h"
#include "chrome/browser/ash/customization/customization_document.h"
#include "chrome/browser/ash/dbus/arc_crosh_service_provider.h"
#include "chrome/browser/ash/dbus/arc_tracing_service_provider.h"
#include "chrome/browser/ash/dbus/ash_dbus_helper.h"
#include "chrome/browser/ash/dbus/chrome_features_service_provider.h"
#include "chrome/browser/ash/dbus/component_updater_service_provider.h"
#include "chrome/browser/ash/dbus/cryptohome_key_delegate_service_provider.h"
#include "chrome/browser/ash/dbus/dlp_files_policy_service_provider.h"
#include "chrome/browser/ash/dbus/drive_file_stream_service_provider.h"
#include "chrome/browser/ash/dbus/encrypted_reporting_service_provider.h"
#include "chrome/browser/ash/dbus/fusebox_service_provider.h"
#include "chrome/browser/ash/dbus/kiosk_info_service_provider.h"
#include "chrome/browser/ash/dbus/libvda_service_provider.h"
#include "chrome/browser/ash/dbus/lock_to_single_user_service_provider.h"
#include "chrome/browser/ash/dbus/machine_learning_decision_service_provider.h"
#include "chrome/browser/ash/dbus/mojo_connection_service_provider.h"
#include "chrome/browser/ash/dbus/printers_service_provider.h"
#include "chrome/browser/ash/dbus/proxy_resolution_service_provider.h"
#include "chrome/browser/ash/dbus/screen_lock_service_provider.h"
#include "chrome/browser/ash/dbus/smb_fs_service_provider.h"
#include "chrome/browser/ash/dbus/virtual_file_request_service_provider.h"
#include "chrome/browser/ash/dbus/vm/vm_applications_service_provider.h"
#include "chrome/browser/ash/dbus/vm/vm_launch_service_provider.h"
#include "chrome/browser/ash/dbus/vm/vm_management_service_provider.h"
#include "chrome/browser/ash/dbus/vm/vm_permission_service_provider.h"
#include "chrome/browser/ash/dbus/vm/vm_sk_forwarding_service_provider.h"
#include "chrome/browser/ash/dbus/vm/vm_wl_service_provider.h"
#include "chrome/browser/ash/events/event_rewriter_delegate_impl.h"
#include "chrome/browser/ash/events/shortcut_mapping_pref_service.h"
#include "chrome/browser/ash/extensions/default_app_order.h"
#include "chrome/browser/ash/extensions/login_screen_ui/ui_handler.h"
#include "chrome/browser/ash/external_metrics/external_metrics.h"
#include "chrome/browser/ash/fwupd/fwupd_download_client_impl.h"
#include "chrome/browser/ash/image_downloader/image_downloader_impl.h"
#include "chrome/browser/ash/input_method/input_method_configuration.h"
#include "chrome/browser/ash/lobster/lobster_client_factory_impl.h"
#include "chrome/browser/ash/locale/startup_settings_cache.h"
#include "chrome/browser/ash/login/demo_mode/demo_session.h"
#include "chrome/browser/ash/login/helper.h"
#include "chrome/browser/ash/login/lock/screen_locker.h"
#include "chrome/browser/ash/login/lock/screen_locker_controller.h"
#include "chrome/browser/ash/login/login_screen_extensions_storage_cleaner.h"
#include "chrome/browser/ash/login/login_wizard.h"
#include "chrome/browser/ash/login/osauth/chrome_auth_parts.h"
#include "chrome/browser/ash/login/quick_unlock/pin_backend.h"
#include "chrome/browser/ash/login/session/chrome_session_manager.h"
#include "chrome/browser/ash/login/session/user_session_manager.h"
#include "chrome/browser/ash/login/signin/token_handle_store_factory.h"
#include "chrome/browser/ash/login/startup_utils.h"
#include "chrome/browser/ash/login/users/avatar/user_image_manager_registry.h"
#include "chrome/browser/ash/login/wizard_controller.h"
#include "chrome/browser/ash/magic_boost/magic_boost_controller.h"
#include "chrome/browser/ash/mahi/web_contents/mahi_web_contents_manager_impl.h"
#include "chrome/browser/ash/net/apn_migrator.h"
#include "chrome/browser/ash/net/bluetooth_pref_state_observer.h"
#include "chrome/browser/ash/net/client_cert_store_kcer.h"
#include "chrome/browser/ash/net/network_health/network_health_manager.h"
#include "chrome/browser/ash/net/network_pref_state_observer.h"
#include "chrome/browser/ash/net/network_throttling_observer.h"
#include "chrome/browser/ash/net/rollback_network_config/rollback_network_config_service.h"
#include "chrome/browser/ash/net/system_proxy_manager.h"
#include "chrome/browser/ash/network_change_manager/network_change_manager_client.h"
#include "chrome/browser/ash/note_taking/note_taking_helper.h"
#include "chrome/browser/ash/notifications/debugd_notification_handler.h"
#include "chrome/browser/ash/notifications/gnubby_notification.h"
#include "chrome/browser/ash/notifications/low_disk_notification.h"
#include "chrome/browser/ash/ownership/owner_settings_service_ash_factory.h"
#include "chrome/browser/ash/performance/doze_mode_power_status_scheduler.h"
#include "chrome/browser/ash/platform_keys/key_permissions/key_permissions_manager_impl.h"
#include "chrome/browser/ash/policy/core/browser_policy_connector_ash.h"
#include "chrome/browser/ash/policy/core/device_local_account.h"
#include "chrome/browser/ash/policy/handlers/lock_to_single_user_manager.h"
#include "chrome/browser/ash/power/auto_screen_brightness/controller.h"
#include "chrome/browser/ash/power/freezer_cgroup_process_manager.h"
#include "chrome/browser/ash/power/idle_action_warning_observer.h"
#include "chrome/browser/ash/power/ml/adaptive_screen_brightness_manager.h"
#include "chrome/browser/ash/power/power_data_collector.h"
#include "chrome/browser/ash/power/power_metrics_reporter.h"
#include "chrome/browser/ash/power/renderer_freezer.h"
#include "chrome/browser/ash/power/smart_charging/smart_charging_manager.h"
#include "chrome/browser/ash/power/suspend_perf_reporter.h"
#include "chrome/browser/ash/printing/enterprise/bulk_printers_calculator_factory.h"
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chrome/browser/ash/profiles/signin_profile_handler.h"
#include "chrome/browser/ash/quick_pair/quick_pair_browser_delegate_impl.h"
#include "chrome/browser/ash/report_controller_initializer/report_controller_initializer.h"
#include "chrome/browser/ash/settings/device_settings_service.h"
#include "chrome/browser/ash/settings/shutdown_policy_forwarder.h"
#include "chrome/browser/ash/smb_client/smb_service_factory.h"
#include "chrome/browser/ash/system/input_device_settings.h"
#include "chrome/browser/ash/system/user_removal_manager.h"
#include "chrome/browser/ash/usb/cros_usb_detector.h"
#include "chrome/browser/ash/video_conference/video_conference_app_service_client.h"
#include "chrome/browser/ash/video_conference/video_conference_ash_feature_client.h"
#include "chrome/browser/ash/video_conference/video_conference_manager_ash.h"
#include "chrome/browser/ash/video_conference/video_conference_manager_client.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/browser_process_platform_part_ash.h"
#include "chrome/browser/component_updater/cros_component_installer_chromeos.h"
#include "chrome/browser/defaults.h"
#include "chrome/browser/device_identity/device_oauth2_token_service_factory.h"
#include "chrome/browser/device_reauth/chromeos/authenticator_chromeos.h"
#include "chrome/browser/device_reauth/chromeos/device_auth_availability_checker_chromeos.h"
#include "chrome/browser/first_run/first_run.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/lifetime/termination_notification.h"
#include "chrome/browser/memory/oom_kills_monitor.h"
#include "chrome/browser/metrics/chrome_feature_list_creator.h"
#include "chrome/browser/metrics/structured/chrome_structured_metrics_delegate.h"
#include "chrome/browser/net/chrome_network_delegate.h"
#include "chrome/browser/net/system_network_context_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/task_manager/task_manager_interface.h"
#include "chrome/browser/tracing/chrome_tracing_delegate.h"
#include "chrome/browser/ui/ash/assistant/assistant_browser_delegate_impl.h"
#include "chrome/browser/ui/ash/keyboard/chrome_keyboard_controller_client.h"
#include "chrome/browser/ui/ash/login/user_adding_screen.h"
#include "chrome/browser/ui/ash/session/session_controller_client_impl.h"
#include "chrome/browser/ui/webui/ash/config/ash_web_ui_config_manager.h"
#include "chrome/browser/ui/webui/ash/emoji/emoji_ui.h"
#include "chromeos/ash/components/attestation/attestation_features.h"
#include "chromeos/ash/components/audio/audio_devices_pref_handler_impl.h"
#include "chromeos/ash/components/audio/cras_audio_handler.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_flusher.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/carrier_lock/carrier_lock_manager.h"
#include "chromeos/ash/components/cryptohome/cryptohome_parameters.h"
#include "chromeos/ash/components/cryptohome/system_salt_getter.h"
#include "chromeos/ash/components/dbus/biod/fake_biod_client.h"
#include "chromeos/ash/components/dbus/constants/cryptohome_key_delegate_constants.h"
#include "chromeos/ash/components/dbus/dbus_thread_manager.h"
#include "chromeos/ash/components/dbus/debug_daemon/debug_daemon_client.h"
#include "chromeos/ash/components/dbus/patchpanel/patchpanel_client.h"
#include "chromeos/ash/components/dbus/services/cros_dbus_service.h"
#include "chromeos/ash/components/dbus/session_manager/fake_session_manager_client.h"
#include "chromeos/ash/components/dbus/session_manager/session_manager_client.h"
#include "chromeos/ash/components/dbus/shill/shill_manager_client.h"
#include "chromeos/ash/components/dbus/userdataauth/fake_userdataauth_client.h"
#include "chromeos/ash/components/disks/disk_mount_manager.h"
#include "chromeos/ash/components/drivefs/fake_drivefs_launcher_client.h"
#include "chromeos/ash/components/fwupd/firmware_update_manager.h"
#include "chromeos/ash/components/geolocation/cached_location_provider.h"
#include "chromeos/ash/components/geolocation/live_location_provider.h"
#include "chromeos/ash/components/geolocation/location_fetcher.h"
#include "chromeos/ash/components/geolocation/system_location_provider.h"
#include "chromeos/ash/components/install_attributes/install_attributes.h"
#include "chromeos/ash/components/language_preferences/language_preferences.h"
#include "chromeos/ash/components/local_search_service/public/cpp/local_search_service_proxy_factory.h"
#include "chromeos/ash/components/logging/log_redirect.h"
#include "chromeos/ash/components/login/auth/auth_events_recorder.h"
#include "chromeos/ash/components/login/login_state/login_state.h"
#include "chromeos/ash/components/login/session/session_termination_manager.h"
#include "chromeos/ash/components/mojo_service_manager/connection_helper.h"
#include "chromeos/ash/components/network/fast_transition_observer.h"
#include "chromeos/ash/components/network/network_cert_loader.h"
#include "chromeos/ash/components/network/network_handler.h"
#include "chromeos/ash/components/network/system_token_cert_db_storage.h"
#include "chromeos/ash/components/pcie_peripheral/ash_usb_detector.h"
#include "chromeos/ash/components/peripheral_notification/peripheral_notification_manager.h"
#include "chromeos/ash/components/policy/device_local_account/device_local_account_type.h"
#include "chromeos/ash/components/power/dark_resume_controller.h"
#include "chromeos/ash/components/report/device_metrics/use_case/real_psm_client_manager.h"
#include "chromeos/ash/components/report/device_metrics/use_case/use_case.h"
#include "chromeos/ash/components/settings/cros_settings.h"
#include "chromeos/ash/components/settings/cros_settings_names.h"
#include "chromeos/ash/components/settings/user_login_permission_tracker.h"
#include "chromeos/ash/components/system/statistics_provider.h"
#include "chromeos/ash/components/system_client_cert/system_client_cert_network_observer.h"
#include "chromeos/ash/components/tpm/tpm_token_loader.h"
#include "chromeos/ash/components/wifi_p2p/wifi_p2p_controller.h"
#include "chromeos/ash/experiences/arc/arc_features.h"
#include "chromeos/ash/experiences/arc/arc_platform_support_impl.h"
#include "chromeos/ash/experiences/arc/arc_util.h"
#include "chromeos/ash/experiences/policy/handlers/quirks/quirks_policy_controller.h"
#include "chromeos/ash/experiences/policy/restriction_schedule/post_logout_notification_controller.h"
#include "chromeos/ash/experiences/policy/restriction_schedule/upcoming_logout_notification_controller.h"
#include "chromeos/ash/services/cros_healthd/private/cpp/data_collector.h"
#include "chromeos/ash/services/cros_healthd/public/cpp/service_connection.h"
#include "chromeos/components/sensors/ash/sensor_hal_dispatcher.h"
#include "chromeos/constants/chromeos_features.h"
#include "chromeos/dbus/power/fake_power_manager_client.h"
#include "chromeos/dbus/power/power_manager_client.h"
#include "chromeos/dbus/power/power_policy_controller.h"
#include "chromeos/services/machine_learning/public/cpp/service_connection.h"
#include "chromeos/version/version_loader.h"
#include "components/account_id/account_id.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "components/device_event_log/device_event_log.h"
#include "components/language/core/browser/pref_names.h"
#include "components/metrics/metrics_service.h"
#include "components/ownership/owner_key_util.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/quirks/quirks_manager.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/services/app_service/public/cpp/app_service_registry.h"
#include "components/session_manager/core/session_manager.h"
#include "components/sync/base/command_line_switches.h"
#include "components/user_manager/known_user.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager.h"
#include "components/user_manager/user_names.h"
#include "components/variations/service/variations_service.h"
#include "content/public/browser/audio_service.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/device_service.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/media_capture_devices.h"
#include "content/public/browser/media_session_service.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/main_function_params.h"
#include "content/public/common/result_codes.h"
#include "dbus/object_path.h"
#include "device/bluetooth/bluetooth_adapter_factory.h"
#include "extensions/common/switches.h"
#include "google_apis/google_api_keys.h"
#include "net/base/network_change_notifier.h"
#include "net/base/network_change_notifier_passive.h"
#include "printing/backend/print_backend.h"
#include "services/audio/public/cpp/sounds/global_sounds_manager.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/cros_system_api/dbus/service_constants.h"
#include "third_party/cros_system_api/dbus/vm_launch/dbus-constants.h"
#include "third_party/cros_system_api/dbus/vm_wl/dbus-constants.h"
#include "ui/base/emoji/emoji_panel_helper.h"
#include "ui/base/ime/ash/ime_keyboard.h"
#include "ui/base/ime/ash/input_method_manager.h"
#include "ui/base/ime/ash/input_method_util.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/pointer/pointer_device.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/ash/pref_names.h"
#include "ui/events/event_utils.h"
#include "ui/message_center/message_center.h"

#if BUILDFLAG(PLATFORM_CFM)
#include "chrome/browser/ash/chromebox_for_meetings/cfm_chrome_services.h"
#endif

#if BUILDFLAG(PLATFORM_CUTTLEFISH) || BUILDFLAG(PLATFORM_SQUID)
#include "chrome/browser/ash/dbus/fjord_oobe_service_provider.h"
#endif

#if BUILDFLAG(USE_CUPS)
#include "chrome/browser/ash/printing/local_printer_impl.h"
#endif

#if BUILDFLAG(IS_CHROMEOS_DEVICE)
#include "components/crash/core/app/crashpad.h"
#endif  // BUILDFLAG(IS_CHROMEOS_DEVICE)

namespace ash {

namespace {

constexpr base::TimeDelta kCachePinAvailabilityDelay = base::Seconds(30);

void ChromeOSVersionCallback(const std::optional<std::string>& version) {
  base::SetLinuxDistro("CrOS " + version.value_or("0.0.0.0"));
}

void ApplySigninProfileModifications(Profile* profile) {
  CHECK(ProfileHelper::IsSigninProfile(profile), base::NotFatalUntil::M161);
  auto* prefs = profile->GetPrefs();

  prefs->SetBoolean(::prefs::kSafeBrowsingEnabled, false);
}

#if !defined(USE_REAL_DBUS_CLIENTS)
FakeSessionManagerClient* FakeSessionManagerClient() {
  auto* fake_session_manager_client = FakeSessionManagerClient::Get();
  CHECK(fake_session_manager_client, base::NotFatalUntil::M161);
  return fake_session_manager_client;
}

chromeos::FakePowerManagerClient* FakePowerManagerClient() {
  chromeos::FakePowerManagerClient* fake_power_manager_client =
      chromeos::FakePowerManagerClient::Get();
  CHECK(fake_power_manager_client, base::NotFatalUntil::M161);
  return fake_power_manager_client;
}

void FakeShutdownSignal() {
  // Receiving SIGTERM would result in `ExitIgnoreUnloadHandlers`.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&chrome::ExitIgnoreUnloadHandlers));
}

void InstallFakeShutdownCalls() {
  FakeSessionManagerClient()->set_stop_session_callback(
      base::BindOnce(&FakeShutdownSignal));
  FakePowerManagerClient()->set_restart_callback(
      base::BindOnce(&FakeShutdownSignal));
}
#endif  // !defined(USE_REAL_DBUS_CLIENTS)

void ShillSetPropertyErrorCallback(std::string_view property_name,
                                   const std::string& error_name,
                                   const std::string& error_message) {
  NET_LOG(ERROR) << "Failed to set shill property " << property_name
                 << ", error:" << error_name << ", message: " << error_message;
}

void RecordLogoutDone() {
  BootTimesRecorder* const boot_times_recorder = BootTimesRecorder::Get();
  boot_times_recorder->AddLogoutTimeMarker("LogoutDone", false);
  boot_times_recorder->WriteLogoutTimes();
}

}  // namespace

namespace internal {

// Wrapper class for initializing D-Bus services and shutting them down.
class DBusServices {
 public:
  explicit DBusServices(
      std::unique_ptr<base::FeatureList::Accessor> feature_list_accessor) {
    chromeos::PowerPolicyController::Initialize(
        chromeos::PowerManagerClient::Get());

    dbus::Bus* system_bus = DBusThreadManager::Get()->IsUsingFakes()
                                ? nullptr
                                : DBusThreadManager::Get()->GetSystemBus();

    // See also PostBrowserStart() where machine_learning_decision_service_ is
    // initialized.

    proxy_resolution_service_ = CrosDBusService::Create(
        system_bus, chromeos::kNetworkProxyServiceName,
        dbus::ObjectPath(chromeos::kNetworkProxyServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<ProxyResolutionServiceProvider>()));

    kiosk_info_service_ = CrosDBusService::Create(
        system_bus, chromeos::kKioskAppServiceName,
        dbus::ObjectPath(chromeos::kKioskAppServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<KioskInfoService>()));

    screen_lock_service_ = CrosDBusService::Create(
        system_bus, chromeos::kScreenLockServiceName,
        dbus::ObjectPath(chromeos::kScreenLockServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<ScreenLockServiceProvider>()));

    virtual_file_request_service_ = CrosDBusService::Create(
        system_bus, chromeos::kVirtualFileRequestServiceName,
        dbus::ObjectPath(chromeos::kVirtualFileRequestServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<VirtualFileRequestServiceProvider>()));

    component_updater_service_ = CrosDBusService::Create(
        system_bus, chromeos::kComponentUpdaterServiceName,
        dbus::ObjectPath(chromeos::kComponentUpdaterServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<ComponentUpdaterServiceProvider>(
                g_browser_process->platform_part()
                    ->component_manager_ash()
                    .get())));

    chrome_features_service_ = CrosDBusService::Create(
        system_bus, chromeos::kChromeFeaturesServiceName,
        dbus::ObjectPath(chromeos::kChromeFeaturesServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<ChromeFeaturesServiceProvider>(
                g_browser_process->local_state(),
                std::move(feature_list_accessor))));

    printers_service_ = CrosDBusService::Create(
        system_bus, chromeos::kPrintersServiceName,
        dbus::ObjectPath(chromeos::kPrintersServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<PrintersServiceProvider>()));

    vm_applications_service_ = CrosDBusService::Create(
        system_bus, vm_tools::apps::kVmApplicationsServiceName,
        dbus::ObjectPath(vm_tools::apps::kVmApplicationsServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<VmApplicationsServiceProvider>()));

    vm_management_service_ = CrosDBusService::Create(
        system_bus, chromeos::kVmManagementServiceName,
        dbus::ObjectPath(chromeos::kVmManagementServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<VmManagementServiceProvider>()));

    vm_launch_service_ = CrosDBusService::Create(
        system_bus, vm_tools::launch::kVmLaunchServiceName,
        dbus::ObjectPath(vm_tools::launch::kVmLaunchServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<VmLaunchServiceProvider>()));

    vm_sk_forwarding_service_ = CrosDBusService::Create(
        system_bus, vm_tools::sk_forwarding::kVmSKForwardingServiceName,
        dbus::ObjectPath(vm_tools::sk_forwarding::kVmSKForwardingServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<VmSKForwardingServiceProvider>()));

    vm_permission_service_ = CrosDBusService::Create(
        system_bus, chromeos::kVmPermissionServiceName,
        dbus::ObjectPath(chromeos::kVmPermissionServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<VmPermissionServiceProvider>()));

    vm_wl_service_ = CrosDBusService::Create(
        system_bus, vm_tools::wl::kVmWlServiceName,
        dbus::ObjectPath(vm_tools::wl::kVmWlServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<VmWlServiceProvider>()));

    drive_file_stream_service_ = CrosDBusService::Create(
        system_bus, drivefs::kDriveFileStreamServiceName,
        dbus::ObjectPath(drivefs::kDriveFileStreamServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<DriveFileStreamServiceProvider>()));

    cryptohome_key_delegate_service_ = CrosDBusService::Create(
        system_bus, cryptohome::kCryptohomeKeyDelegateServiceName,
        dbus::ObjectPath(cryptohome::kCryptohomeKeyDelegateServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<CryptohomeKeyDelegateServiceProvider>(
                g_browser_process->local_state())));

    encrypted_reporting_service_ = CrosDBusService::Create(
        system_bus, chromeos::kChromeReportingServiceName,
        dbus::ObjectPath(chromeos::kChromeReportingServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<EncryptedReportingServiceProvider>()));

    smb_fs_service_ =
        CrosDBusService::Create(system_bus, smbfs::kSmbFsServiceName,
                                dbus::ObjectPath(smbfs::kSmbFsServicePath),
                                CrosDBusService::CreateServiceProviderList(
                                    std::make_unique<SmbFsServiceProvider>()));

    lock_to_single_user_service_ = CrosDBusService::Create(
        system_bus, lock_to_single_user::kLockToSingleUserServiceName,
        dbus::ObjectPath(lock_to_single_user::kLockToSingleUserServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<LockToSingleUserServiceProvider>()));

    fusebox_service_ = CrosDBusService::Create(
        system_bus, fusebox::kFuseBoxServiceName,
        dbus::ObjectPath(fusebox::kFuseBoxServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<FuseBoxServiceProvider>()));

    mojo_connection_service_ = CrosDBusService::Create(
        system_bus,
        ::mojo_connection_service::kMojoConnectionServiceServiceName,
        dbus::ObjectPath(
            ::mojo_connection_service::kMojoConnectionServiceServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<MojoConnectionServiceProvider>()));

    dlp_files_policy_service_ = CrosDBusService::Create(
        system_bus, dlp::kDlpFilesPolicyServiceName,
        dbus::ObjectPath(dlp::kDlpFilesPolicyServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<DlpFilesPolicyServiceProvider>()));

    if (arc::IsArcVmEnabled()) {
      if (ChromeTracingDelegate::IsSystemWideTracingEnabled()) {
        arc_tracing_service_ = CrosDBusService::Create(
            system_bus, arc::tracing::kArcTracingServiceName,
            dbus::ObjectPath(arc::tracing::kArcTracingServicePath),
            CrosDBusService::CreateServiceProviderList(
                std::make_unique<ArcTracingServiceProvider>()));
      }

      libvda_service_ = CrosDBusService::Create(
          system_bus, libvda::kLibvdaServiceName,
          dbus::ObjectPath(libvda::kLibvdaServicePath),
          CrosDBusService::CreateServiceProviderList(
              std::make_unique<LibvdaServiceProvider>()));
    }

    arc_crosh_service_ = CrosDBusService::Create(
        system_bus, arc::crosh::kArcCroshServiceName,
        dbus::ObjectPath(arc::crosh::kArcCroshServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<ArcCroshServiceProvider>()));

#if BUILDFLAG(PLATFORM_CUTTLEFISH) || BUILDFLAG(PLATFORM_SQUID)
    fjord_oobe_service_ = CrosDBusService::Create(
        system_bus, chromeos::kFjordOobeServiceName,
        dbus::ObjectPath(chromeos::kFjordOobeServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<FjordOobeServiceProvider>()));
#endif

    // Initialize PowerDataCollector after DBusThreadManager is initialized.
    PowerDataCollector::Initialize();

    LoginState::Initialize();
    TPMTokenLoader::Initialize();
    NetworkCertLoader::Initialize();

    disks::DiskMountManager::Initialize();

    WifiP2PController::Initialize();
    NetworkHandler::Initialize();

    chromeos::sensors::SensorHalDispatcher::Initialize();
    chromeos::sensors::SensorHalDispatcher::GetInstance()
        ->TryToEstablishMojoChannelByServiceManager();

    DeviceSettingsService::Get()->StartProcessing(
        g_browser_process->local_state(), SessionManagerClient::Get(),
        OwnerSettingsServiceAshFactory::GetInstance()->GetOwnerKeyUtil());
  }

  void CreateMachineLearningDecisionProvider() {
    dbus::Bus* system_bus = DBusThreadManager::Get()->IsUsingFakes()
                                ? nullptr
                                : DBusThreadManager::Get()->GetSystemBus();
    // TODO(alanlxl): update Ml here to MachineLearning after powerd is
    // uprevved.
    machine_learning_decision_service_ = CrosDBusService::Create(
        system_bus, chromeos::kMlDecisionServiceName,
        dbus::ObjectPath(chromeos::kMlDecisionServicePath),
        CrosDBusService::CreateServiceProviderList(
            std::make_unique<MachineLearningDecisionServiceProvider>()));
  }

  DBusServices(const DBusServices&) = delete;
  DBusServices& operator=(const DBusServices&) = delete;

  ~DBusServices() {
    rollback_network_config::Shutdown();
    chromeos::sensors::SensorHalDispatcher::Shutdown();
    NetworkHandler::Shutdown();
    WifiP2PController::Shutdown();
    disks::DiskMountManager::Shutdown();
    LoginState::Shutdown();
    NetworkCertLoader::Shutdown();
    TPMTokenLoader::Shutdown();
    arc_tracing_service_.reset();
    proxy_resolution_service_.reset();
    kiosk_info_service_.reset();
    printers_service_.reset();
    virtual_file_request_service_.reset();
    component_updater_service_.reset();
    chrome_features_service_.reset();
    vm_applications_service_.reset();
    vm_management_service_.reset();
    vm_launch_service_.reset();
    vm_sk_forwarding_service_.reset();
    vm_permission_service_.reset();
    vm_wl_service_.reset();
    drive_file_stream_service_.reset();
    cryptohome_key_delegate_service_.reset();
    encrypted_reporting_service_.reset();
    lock_to_single_user_service_.reset();
    fusebox_service_.reset();
    mojo_connection_service_.reset();
    arc_crosh_service_.reset();
#if BUILDFLAG(PLATFORM_CUTTLEFISH) || BUILDFLAG(PLATFORM_SQUID)
    fjord_oobe_service_.reset();
#endif
    PowerDataCollector::Shutdown();
    chromeos::PowerPolicyController::Shutdown();
    device::BluetoothAdapterFactory::Shutdown();
  }

  void PreAshShutdown() {
    // Services depending on ash should be released here.
    machine_learning_decision_service_.reset();
  }

 private:
  std::unique_ptr<CrosDBusService> proxy_resolution_service_;
  std::unique_ptr<CrosDBusService> kiosk_info_service_;
  std::unique_ptr<CrosDBusService> printers_service_;
  std::unique_ptr<CrosDBusService> screen_lock_service_;
  std::unique_ptr<CrosDBusService> virtual_file_request_service_;
  std::unique_ptr<CrosDBusService> component_updater_service_;
  std::unique_ptr<CrosDBusService> chrome_features_service_;
  std::unique_ptr<CrosDBusService> vm_applications_service_;
  std::unique_ptr<CrosDBusService> vm_management_service_;
  std::unique_ptr<CrosDBusService> vm_launch_service_;
  std::unique_ptr<CrosDBusService> vm_sk_forwarding_service_;
  std::unique_ptr<CrosDBusService> vm_permission_service_;
  std::unique_ptr<CrosDBusService> vm_wl_service_;
  std::unique_ptr<CrosDBusService> drive_file_stream_service_;
  std::unique_ptr<CrosDBusService> cryptohome_key_delegate_service_;
  std::unique_ptr<CrosDBusService> encrypted_reporting_service_;
  std::unique_ptr<CrosDBusService> libvda_service_;
  std::unique_ptr<CrosDBusService> machine_learning_decision_service_;
  std::unique_ptr<CrosDBusService> smb_fs_service_;
  std::unique_ptr<CrosDBusService> lock_to_single_user_service_;
  std::unique_ptr<CrosDBusService> fusebox_service_;
  std::unique_ptr<CrosDBusService> mojo_connection_service_;
  std::unique_ptr<CrosDBusService> dlp_files_policy_service_;
  std::unique_ptr<CrosDBusService> arc_tracing_service_;
  std::unique_ptr<CrosDBusService> arc_crosh_service_;
#if BUILDFLAG(PLATFORM_CUTTLEFISH) || BUILDFLAG(PLATFORM_SQUID)
  std::unique_ptr<CrosDBusService> fjord_oobe_service_;
#endif
};

}  // namespace internal

// ChromeBrowserMainPartsAsh ---------------------------------------------------

ChromeBrowserMainPartsAsh::ChromeBrowserMainPartsAsh(bool is_integration_test,
                                                     StartupData* startup_data)
    : ChromeBrowserMainPartsLinux(is_integration_test, startup_data),
      feature_list_accessor_(
          ChromeFeatureListCreator::GetInstance()
              ->GetAndClearFeatureListAccessor(
                  base::PassKey<ChromeBrowserMainPartsAsh>())) {}

ChromeBrowserMainPartsAsh::~ChromeBrowserMainPartsAsh() {
  // Fallback for teardown paths that do not terminate at
  // `ShutdownPhase::kDone` (such as tests, sanitizers, or kill-switch runs).
  RecordLogoutDone();
}

// content::BrowserMainParts and ChromeBrowserMainExtraParts overrides ---------

int ChromeBrowserMainPartsAsh::PreEarlyInitialization() {
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();

  // Initialize mojo service manager. Note that this depends on the
  // |mojo_ipc_support_| in |content::BrowserMainLoop| to be created. This
  // should be initialized before sending any mojo invitations. Thus, those dbus
  // service which send mojo invitation should be initialized after.
  mojo_service_manager_closer_ =
      mojo_service_manager::CreateConnectionAndPassCloser();

  if (command_line->HasSwitch(switches::kGuestSession)) {
    // Disable sync and extensions if we're in "browse without sign-in" mode.
    command_line->AppendSwitch(::syncer::kDisableSync);
    command_line->AppendSwitch(extensions::switches::kDisableExtensions);
    browser_defaults::bookmarks_enabled = false;
  }

  // If we're not running on real Chrome OS hardware (or under VM), and are not
  // showing the login manager or attempting a command line login, login with a
  // stub user.
  if (!base::SysInfo::IsRunningOnChromeOS() &&
      !command_line->HasSwitch(switches::kLoginManager) &&
      !command_line->HasSwitch(switches::kLoginUser) &&
      !command_line->HasSwitch(switches::kGuestSession)) {
    command_line->AppendSwitchASCII(
        switches::kLoginUser,
        cryptohome::Identification(user_manager::StubAccountId()).id());
    if (!command_line->HasSwitch(switches::kLoginProfile)) {
      command_line->AppendSwitchASCII(
          switches::kLoginProfile,
          BrowserContextHelper::kTestUserBrowserContextDirName);
    }
    LOG(WARNING)
        << "Running as stub user with profile dir: "
        << command_line->GetSwitchValuePath(switches::kLoginProfile).value();
  }

  // DBus is initialized in ChromeMainDelegate::PostEarlyInitialization().
  CHECK(DBusThreadManager::IsInitialized());

  // Triggers the installation as earlier as possible.
  DocumentScannerInstaller::GetInstance()->TriggerInstall();

  if (auto* fake_biod_client = FakeBiodClient::Get()) {
    // The Fake biod saves the fake records to the ash::DIR_USER_DATA
    // directory, since we can't retrieve this path from chromeos
    // we have to pass it in this way.
    base::FilePath user_data_dir;
    base::PathService::Get(ash::DIR_USER_DATA, &user_data_dir);
    fake_biod_client->SetFakeUserDataDir(std::move(user_data_dir));
  }

#if !defined(USE_REAL_DBUS_CLIENTS)
  // USE_REAL_DBUS clients may be undefined even if the device is using real
  // dbus clients.
  if (!base::SysInfo::IsRunningOnChromeOS()) {
    if (command_line->HasSwitch(switches::kFakeDriveFsLauncherChrootPath) &&
        command_line->HasSwitch(switches::kFakeDriveFsLauncherSocketPath)) {
      drivefs::FakeDriveFsLauncherClient::Init(
          command_line->GetSwitchValuePath(
              switches::kFakeDriveFsLauncherChrootPath),
          command_line->GetSwitchValuePath(
              switches::kFakeDriveFsLauncherSocketPath));
    }

    base::FilePath user_data_dir;
    base::PathService::Get(ash::DIR_USER_DATA, &user_data_dir);
    FakeUserDataAuthClient::Get()->SetUserDataDir(std::move(user_data_dir));
    // Set a default password factor when `--login-manager` is used in
    // non-testing mode.
    if (command_line->HasSwitch(switches::kLoginManager) &&
        !is_integration_test()) {
      FakeUserDataAuthClient::Get()->set_add_default_password_factor(true);
    }

    // If we're not running on a device, i.e. either in a test or in ash Chrome
    // on linux, fake dbus calls that would result in a shutdown of Chrome by
    // the system.
    InstallFakeShutdownCalls();
  }
#endif  // !defined(USE_REAL_DBUS_CLIENTS)

  return ChromeBrowserMainPartsLinux::PreEarlyInitialization();
}

void ChromeBrowserMainPartsAsh::PreCreateMainMessageLoop() {
  // Initialize session manager in early stage in case others want to listen
  // to session state change right after browser is started.
  g_browser_process->platform_part()->InitializeSessionManager();

  ChromeBrowserMainPartsLinux::PreCreateMainMessageLoop();
}

void ChromeBrowserMainPartsAsh::PostCreateMainMessageLoop() {
  // Used by ChromeOS components to retrieve the system token certificate
  // database.
  SystemTokenCertDbStorage::Initialize();

  // device_event_log must be initialized after the message loop.
  device_event_log::Initialize(0 /* default max entries */);

  // This has to be initialized before DBusServices
  // (ComponentUpdaterServiceProvider).
  g_browser_process->platform_part()->InitializeComponentManager();

  dbus_services_ = std::make_unique<internal::DBusServices>(
      std::move(feature_list_accessor_));

  // Need to be done after LoginState has been initialized in DBusServices().
  ::memory::MemoryKillsMonitor::Initialize();

  ChromeBrowserMainPartsLinux::PostCreateMainMessageLoop();
}

int ChromeBrowserMainPartsAsh::PreCreateThreads() {
  int result_code = ChromeBrowserMainPartsLinux::PreCreateThreads();
  if (result_code == content::RESULT_CODE_NORMAL_EXIT &&
      ash::features::IsLoginScreenProxyClientCertAuthEnabled()) {
    g_browser_process->system_network_context_manager()
        ->EnableDefaultURLLoaderNetworkObserver();
  }

  arc_platform_support_ = std::make_unique<arc::ArcPlatformSupportImpl>();
  arc_platform_support_->CheckDlcRequirement();

  return result_code;
}

// Threads are initialized between CreateMainMessageLoop and MainMessageLoopRun.
// about_flags settings are applied in ChromeBrowserMainParts::PreCreateThreads.
int ChromeBrowserMainPartsAsh::PreMainMessageLoopRun() {
  network_change_manager_client_ = std::make_unique<NetworkChangeManagerClient>(
      static_cast<net::NetworkChangeNotifierPassive*>(
          content::GetNetworkChangeNotifier()));

  // Set the crypto thread after the IO thread has been created/started.
  TPMTokenLoader::Get()->SetCryptoTaskRunner(
      content::GetIOThreadTaskRunner({}));

  // Initialize NSS database for system token.
  system_token_certdb_initializer_ =
      std::make_unique<SystemTokenCertDBInitializer>(
          g_browser_process->local_state());

  system_token_key_permissions_manager_ = platform_keys::
      KeyPermissionsManagerImpl::CreateSystemTokenKeyPermissionsManager(
          g_browser_process->local_state());

  mojo::PendingRemote<media_session::mojom::MediaControllerManager>
      media_controller_manager;
  content::GetMediaSessionService().BindMediaControllerManager(
      media_controller_manager.InitWithNewPipeAndPassReceiver());
  CrasAudioHandler::InitializeDelegate(
      std::move(media_controller_manager),
      new AudioDevicesPrefHandlerImpl(g_browser_process->local_state()),
      std::make_unique<CrasAudioHandlerDelegateImpl>());

  audio_survey_handler_ = std::make_unique<AudioSurveyHandler>();

  camera_general_survey_handler_ =
      std::make_unique<CameraGeneralSurveyHandler>();

  content::MediaCaptureDevices::GetInstance()->AddVideoCaptureObserver(
      CrasAudioHandler::Get()->GetVideoCaptureObserver(
          content::GetIOThreadTaskRunner({})));

#if !BUILDFLAG(IS_CHROMEOS_DEVICE)
  // While on ChromeOS devices in production, /var/cache/display_profiles
  // is used, but it is not available in linux-chromeos.
  // So, we'll use "${DIR_USER_DATA}/display_profiles" in linux-chromeos
  // then.
  base::FilePath user_data_dir;
  base::PathService::Get(ash::DIR_USER_DATA, &user_data_dir);
  CHECK(user_data_dir.IsAbsolute());
  CHECK(base::PathService::OverrideAndCreateIfNeeded(
      ash::DIR_DEVICE_DISPLAY_PROFILES,
      user_data_dir.Append("display_profiles"),
      /*is_absolute=*/true,
      /*create=*/false));
#endif
  quirks::QuirksManager::Initialize(
      google_apis::GetAPIKey(), g_browser_process->local_state(),
      g_browser_process->system_network_context_manager()
          ->GetSharedURLLoaderFactory());
  quirks_policy_controller_ = std::make_unique<policy::QuirksPolicyController>(
      quirks::QuirksManager::Get(), ash::CrosSettings::Get());

  // Start loading machine statistics here. StatisticsProvider::Shutdown()
  // will ensure that loading is aborted on early exit.
  bool load_oem_statistics = !StartupUtils::IsOobeCompleted(
      CHECK_DEREF(g_browser_process->local_state()));
  system::StatisticsProvider::GetInstance()->StartLoadingMachineStatistics(
      load_oem_statistics);

  DeviceOAuth2TokenServiceFactory::Initialize(
      g_browser_process->system_network_context_manager()
          ->GetSharedURLLoaderFactory(),
      g_browser_process->local_state(), g_browser_process->os_crypt_async());

  fast_transition_observer_ = std::make_unique<FastTransitionObserver>(
      g_browser_process->local_state());
  network_throttling_observer_ = std::make_unique<NetworkThrottlingObserver>(
      g_browser_process->local_state());

  g_browser_process->platform_part()->InitializeSchedulerConfigurationManager();
  arc_service_launcher_ = std::make_unique<arc::ArcServiceLauncher>(
      g_browser_process->local_state(),
      g_browser_process->GetFeatures()->application_locale_storage(),
      g_browser_process->metrics_service(),
      g_browser_process->shared_url_loader_factory(),
      g_browser_process->platform_part()->scheduler_configuration_manager());

  // This should be created after ArcServiceLauncher creation.
  doze_mode_power_status_scheduler_ =
      std::make_unique<DozeModePowerStatusScheduler>(
          g_browser_process->local_state());

  session_termination_manager_ = std::make_unique<SessionTerminationManager>();
  app_terminating_subscription_ = browser_shutdown::AddAppTerminatingCallback(
      session_termination_manager_->GetClosureNotifyingAppTerminating());

  // This should be in PreProfileInit but it needs to be created before the
  // policy connector is started.
  bulk_printers_calculator_factory_ =
      std::make_unique<BulkPrintersCalculatorFactory>();

#if BUILDFLAG(PLATFORM_CFM)
  cfm::InitializeCfmServices();
#endif  // BUILDFLAG(PLATFORM_CFM)

  SystemProxyManager::Initialize(g_browser_process->local_state());

  debugd_notification_handler_ =
      std::make_unique<DebugdNotificationHandler>(DebugDaemonClient::Get());

  auth_events_recorder_ =
      base::WrapUnique<AuthEventsRecorder>(new AuthEventsRecorder());

  auth_parts_ =
      std::make_unique<ChromeAuthParts>(g_browser_process->local_state());

  return ChromeBrowserMainPartsLinux::PreMainMessageLoopRun();
}

void ChromeBrowserMainPartsAsh::PreProfileInit() {
  // -- This used to be in ChromeBrowserMainParts::PreMainMessageLoopRun()
  // -- immediately before Profile creation().

  // PreProfileInit() is not always called if no browser process is started
  // (e.g. during some browser tests). Set a boolean so that we do not try to
  // destroy singletons that are initialized here.
  pre_profile_init_called_ = true;

  // Now that the file thread exists we can record our stats.
  BootTimesRecorder::Get()->RecordChromeMainStats();

  // -- This used to be in ChromeBrowserMainParts::PreMainMessageLoopRun()
  // -- just before CreateProfile().

  g_browser_process->platform_part()->InitializeUserManager();

  user_session_manager_ = std::make_unique<UserSessionManager>(
      g_browser_process->local_state(),
      g_browser_process->GetFeatures()->application_locale_storage(),
      g_browser_process->shared_url_loader_factory(),
      g_browser_process->platform_part()->browser_policy_connector_ash(),
      g_browser_process->platform_part()->component_manager_ash());

  services_customization_document_ =
      std::make_unique<ServicesCustomizationDocument>(
          g_browser_process->local_state(),
          g_browser_process->GetFeatures()->application_locale_storage(),
          g_browser_process->shared_url_loader_factory());

  // List of instances providing KeyedService related services.
  app_service_registry_ = std::make_unique<apps::AppServiceRegistry>();
  bookmark_model_provider_ = std::make_unique<BookmarkModelProviderImpl>();
  consent_auditor_provider_ = std::make_unique<ConsentAuditorProviderImpl>();
  desk_sync_service_provider_ = std::make_unique<DeskSyncServiceProviderImpl>();
  favicon_service_provider_ = std::make_unique<FaviconServiceProviderImpl>();
  feature_engagement_tracker_provider_ =
      std::make_unique<FeatureEngagementTrackerProviderImpl>();
  history_service_provider_ = std::make_unique<HistoryServiceProviderImpl>();
  identity_manager_provider_ = std::make_unique<IdentityManagerProviderImpl>();
  manta_service_provider_ = std::make_unique<MantaServiceProviderImpl>();
  media_device_salt_service_provider_ =
      std::make_unique<MediaDeviceSaltServiceProviderImpl>();
  password_reuse_manager_provider_ =
      std::make_unique<PasswordReuseManagerProviderImpl>();
  supervised_user_service_provider_ =
      std::make_unique<SupervisedUserServiceProviderImpl>();
  sync_service_provider_ = std::make_unique<SyncServiceProviderImpl>();
  template_url_service_provider_ =
      std::make_unique<TemplateURLServiceProviderImpl>();
  trusted_vault_service_provider_ =
      std::make_unique<TrustedVaultServiceProviderImpl>();
  wifi_configuration_sync_service_provider_ =
      std::make_unique<WifiConfigurationSyncServiceProviderImpl>();

  token_handle_store_factory_ = std::make_unique<TokenHandleStoreFactory>(
      g_browser_process->local_state());

  quick_unlock::PinBackend::Initialize(g_browser_process->local_state());

  bluetooth_log_controller_ = std::make_unique<ash::BluetoothLogController>(
      user_manager::UserManager::Get());

  if (ash::features::IsLoginScreenProxyClientCertAuthEnabled()) {
    system_client_cert_observer_ = std::make_unique<
        SystemClientCertNetworkObserver>(
        session_manager::SessionManager::Get(),
        user_manager::UserManager::Get(), g_browser_process->local_state(),
        g_browser_process->platform_part()
            ->browser_policy_connector_ash()
            ->GetDevicePolicyCertificateProvider(),
        base::BindRepeating([]() {
          if (SystemNetworkContextManager::HasInstance()) {
            SystemNetworkContextManager::GetInstance()->FlushClientCertCache();
          }
        }),
        base::BindRepeating([](int32_t /*network_traffic_annotation_id_hash*/,
                               base::ByteSize recv_bytes,
                               base::ByteSize sent_bytes) {
          // Keep in sync with
          // `ChromeContentBrowserClient::OnNetworkServiceDataUseUpdate()`.
          task_manager::TaskManagerInterface::
              UpdateAccumulatedStatsNetworkForRoute(
                  content::GlobalRenderFrameHostId(), recv_bytes, sent_bytes);
        }),
        base::BindRepeating(&ClientCertStoreKcer::CreateForDevice));
    g_browser_process->system_network_context_manager()
        ->SetDefaultURLLoaderNetworkObserverBinder(base::BindRepeating(
            &SystemClientCertNetworkObserver::BindReceiver,
            base::Unretained(system_client_cert_observer_.get())));
  }

  // Registers `SmbServiceFactory` with `SessionManagerObserver` to instantiate
  // `SmbService` when the user session task is completed if
  // `kSmbServiceIsCreatedOnUserSessionStartUpTaskCompleted` is enabled.
  // If you register it in the `SmbServiceFactory` constructor, it will be
  // called in the unit test, requiring the preparation of various objects.
  if (base::FeatureList::IsEnabled(
          features::kSmbServiceIsCreatedOnUserSessionStartUpTaskCompleted)) {
    smb_client::SmbServiceFactory::GetInstance()
        ->StartObservingSessionManager();
  }

  // Enable per-user metrics support as soon as user_manager is created.
  g_browser_process->metrics_service()->InitPerUserMetrics();

  g_browser_process->platform_part()
      ->InitializeDeviceRestrictionScheduleController();

  user_adding_screen_ = std::make_unique<UserAddingScreen>(
      g_browser_process->local_state(), g_browser_process->metrics_service(),
      g_browser_process->GetFeatures()->application_locale_storage(),
      g_browser_process->shared_url_loader_factory(),
      g_browser_process->platform_part()->browser_policy_connector_ash(),
      g_browser_process->platform_part()->component_manager_ash(),
      g_browser_process->platform_part()
          ->device_restriction_schedule_controller(),
      g_browser_process->platform_part()
          ->multi_user_sign_in_policy_controller(),
      g_browser_process->platform_part()->GetSystemClock());

  screen_locker_controller_ = std::make_unique<ScreenLockerController>(
      g_browser_process->local_state(),
      g_browser_process->GetFeatures()->application_locale_storage(),
      g_browser_process->shared_url_loader_factory(),
      g_browser_process->platform_part()->browser_policy_connector_ash(),
      SessionManagerClient::Get(), session_termination_manager_.get(),
      session_manager::SessionManager::Get(), user_manager::UserManager::Get(),
      user_adding_screen_.get(),
      g_browser_process->platform_part()
          ->multi_user_sign_in_policy_controller(),
      g_browser_process->platform_part()->GetSystemClock());

  // This forces the ProfileManager to be created and register for the
  // notification it needs to track the logged in user.
  g_browser_process->profile_manager();

  // Must come after User Manager is inited.
  lock_to_single_user_manager_ =
      std::make_unique<policy::LockToSingleUserManager>();

  // TODO(crbug.com/40203434): Remove this object once
  // kDeviceI18nShortcutsEnabled policy is deprecated.
  shortcut_mapping_pref_service_ = std::make_unique<ShortcutMappingPrefService>(
      *g_browser_process->local_state());

  // AccessibilityManager and SystemKeyEventListener use InputMethodManager.
  input_method::Initialize(
      g_browser_process->local_state(),
      g_browser_process->GetFeatures()->application_locale_storage());

  // keyboard::KeyboardController initializes ChromeKeyboardUI which depends
  // on ChromeKeyboardControllerClient.
  chrome_keyboard_controller_client_ = ChromeKeyboardControllerClient::Create();

  // Instantiate ProfileHelper as some following code depending on this
  // behavior.
  // TODO(crbug.com/40225390): Switch to explicit initialization.
  ProfileHelper::Get();
  signin_profile_handler_ = std::make_unique<SigninProfileHandler>();

  // If kLoginUser is passed this indicates that user has already
  // logged in and we should behave accordingly.
  bool immediate_login =
      base::CommandLine::ForCurrentProcess()->HasSwitch(switches::kLoginUser);
  if (immediate_login) {
    // Redirects Chrome logging to the user data dir.
    RedirectChromeLogging(*base::CommandLine::ForCurrentProcess());
  }
  app_order_loader_ =
      std::make_unique<chromeos::default_app_order::ExternalLoader>(
          std::string(g_browser_process->GetFeatures()
                          ->application_locale_storage()
                          ->GetTag()
                          .tag_string()),
          /*async=*/!immediate_login);

  audio::GlobalSoundsManager::Create(
      content::GetAudioServiceStreamFactoryBinder());

  // |arc_service_launcher_| must be initialized before NoteTakingHelper.
  NoteTakingHelper::Initialize();

  AccessibilityManager::Initialize(
      g_browser_process->local_state(),
      g_browser_process->GetFeatures()->application_locale_storage());

  // Initialize magnification manager before ash tray is created. And this
  // must be placed after UserManager initialization.
  MagnificationManager::Initialize();

  g_browser_process->platform_part()->InitializeAshProxyMonitor();

  // Has to be initialized before |assistant_delegate_|;
  image_downloader_ = std::make_unique<ImageDownloaderImpl>();

  assistant_delegate_ = std::make_unique<AssistantBrowserDelegateImpl>();

  quick_pair_delegate_ =
      std::make_unique<quick_pair::QuickPairBrowserDelegateImpl>();

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
      base::BindOnce(&chromeos::version_loader::GetVersion,
                     chromeos::version_loader::VERSION_FULL),
      base::BindOnce(&ChromeOSVersionCallback));

  kiosk_controller_ = std::make_unique<KioskControllerImpl>(
      g_browser_process->local_state(),
      g_browser_process->shared_url_loader_factory(),
      g_browser_process->platform_part()->browser_policy_connector_ash(),
      user_manager::UserManager::Get());

  ambient_client_ = std::make_unique<AmbientClientImpl>();

  // Set |local_state| for LocalSearchServiceProxyFactory.
  local_search_service::LocalSearchServiceProxyFactory::GetInstance()
      ->SetLocalState(g_browser_process->local_state());

  // Make sure that wallpaper boot transition and other delays in OOBE
  // are disabled for tests and kiosk app launch by default.
  // Individual tests may enable them if they want.
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          ::switches::kTestType) ||
      ShouldAutoLaunchKioskApp(*base::CommandLine::ForCurrentProcess(),
                               CHECK_DEREF(g_browser_process->local_state()))) {
    WizardController::SetZeroDelays();
  }

  // Initialize `SystemLocationProvider` for the system parts.
  if (chromeos::features::IsCachedLocationProviderEnabled()) {
    SystemLocationProvider::Initialize(std::make_unique<CachedLocationProvider>(
        std::make_unique<LocationFetcher>(
            g_browser_process->shared_url_loader_factory())));
  } else {
    SystemLocationProvider::Initialize(std::make_unique<LiveLocationProvider>(
        std::make_unique<LocationFetcher>(
            g_browser_process->shared_url_loader_factory())));
  }

  // Instantiate TImeZoneResolverManager here, so it subscribes to
  // SessionManager and profile creation notification is properly propagated.
  g_browser_process->platform_part()->InitializeTimezoneResolverManager();

  // On Chrome OS, Chrome does not exit when all browser windows are closed.
  // UnregisterKeepAlive is called from chrome::HandleAppExitingForPlatform.
  if (!base::CommandLine::ForCurrentProcess()->HasSwitch(
          ash::switches::kDisableZeroBrowsersOpenForTests)) {
    g_browser_process->platform_part()->RegisterKeepAlive();
  }

  user_login_permission_tracker_ =
      std::make_unique<ash::UserLoginPermissionTracker>(
          ash::CrosSettings::Get());

  browser_controller_ = std::make_unique<ash::BrowserControllerImpl>();

  // NOTE: Calls ChromeBrowserMainParts::PreProfileInit() which calls
  // ChromeBrowserMainExtraPartsAsh::PreProfileInit() which initializes
  // `Shell`.
  ChromeBrowserMainPartsLinux::PreProfileInit();

  // Must be created after `ChromeBrowserMainPartsLinux::PreProfileInit()`
  // (which initializes `Shell` and `MessageCenter`) and before
  // `if (immediate_login)` (so it is not skipped by the early return for a
  // removed device-local account and is constructed before
  // `SessionManager::CreateSession()` on crash-restart to observe
  // `OnSessionCreated()`).
  restriction_schedule_upcoming_logout_notification_controller_ =
      std::make_unique<
          policy::restriction_schedule::UpcomingLogoutNotificationController>(
          session_manager::SessionManager::Get(),
          message_center::MessageCenter::Get(),
          g_browser_process->platform_part()
              ->device_restriction_schedule_controller());

  // Must be created after `ChromeBrowserMainPartsLinux::PreProfileInit()`
  // (which initializes `Shell` and `MessageCenter`), before
  // `if (immediate_login)` (same reason as above), and before
  // `DeviceDisablingManager` registers its observer in
  // `ChromeBrowserMainExtraPartsAsh::PostProfileInit()` (so that
  // `kDeviceRestrictionScheduleShowPostLogoutNotification` is set before
  // `RestartToLoginScreen()` commits local state before exiting).
  restriction_schedule_post_logout_notification_controller_ = std::make_unique<
      policy::restriction_schedule::PostLogoutNotificationController>(
      g_browser_process->local_state(), session_manager::SessionManager::Get(),
      message_center::MessageCenter::Get(),
      g_browser_process->platform_part()
          ->device_restriction_schedule_controller());

  arc_service_launcher_->Initialize();

  // Needs to be initialized after `Shell`.
  chrome_keyboard_controller_client_->Init(KeyboardController::Get());

  // Initialize the keyboard before any session state changes (i.e. before
  // loading the default profile).
  keyboard::InitializeKeyboardResources();

  magic_boost_controller_ = std::make_unique<ash::MagicBoostControllerImpl>();

  chromeos::machine_learning::ServiceConnection::GetInstance()->Initialize();

  // CoralController depends on machine_learning::ServiceConnection, so needs to
  // be initialized after it.
  if (features::IsCoralFeatureEnabled()) {
    Shell::Get()->coral_controller()->Initialize(
        g_browser_process->GetFeatures()
            ->application_locale_storage()
            ->GetTag()
            .WithLanguageSubtagOnly());
  }

  metrics::structured::ChromeStructuredMetricsDelegate::Get()->Initialize();

  // Initialize Cellular Carrier Lock provisioning manager before login
  carrier_lock_manager_ = carrier_lock::CarrierLockManager::Create(
      g_browser_process->local_state(), g_browser_process->gcm_driver(),
      g_browser_process->shared_url_loader_factory());

  if (immediate_login) {
    const user_manager::CryptohomeId cryptohome_id(
        base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
            switches::kLoginUser));
    user_manager::KnownUser known_user(g_browser_process->local_state());
    const AccountId account_id(
        known_user.GetAccountIdByCryptohomeId(cryptohome_id));

    user_manager::UserManager* user_manager = user_manager::UserManager::Get();

    if (policy::IsDeviceLocalAccountUser(account_id.GetUserEmail()) &&
        !user_manager->IsKnownUser(account_id)) {
      // When a device-local account is removed, its policy is deleted from disk
      // immediately. If a session using this account happens to be in progress,
      // the session is allowed to continue with policy served from an in-memory
      // cache. If Chrome crashes later in the session, the policy becomes
      // completely unavailable. Exit the session in that case, rather than
      // allowing it to continue without policy. Allow the initialization flow
      // to finish before exiting to avoid dead-lock issues on D-Bus, as
      // encountered on crbug.com/40091196.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce([]() {
            session_manager::SessionManager::Get()->RequestSignOut();
          }));
      return;
    }

    auto& session_manager = CHECK_DEREF(session_manager::SessionManager::Get());
    CHECK(session_manager.sessions().empty());

    bool created = false;
    if (!user_manager->FindUser(account_id)) {
      // TODO(crbug.com/278643115): Because we know here's browser_restart,
      // the user_type calculation can be much simplified.
      user_manager::UserType user_type = user_manager->CalculateUserType(
          account_id, /*user=*/nullptr, /*browser_restart=*/true,
          /*is_child=*/false);
      // If there's no User found, that means, in the previous Chrome process,
      // the user was ephemeral (including Guest).
      created = user_manager->EnsureUser(account_id, user_type,
                                         /*is_ephemeral=*/true);
    }

    // In case of multi-profiles --login-profile will contain username_hash.
    std::string username_hash =
        base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
            switches::kLoginProfile);
    session_manager.CreateSession(account_id, username_hash, created,
                                  /*has_active_session=*/false);

    // If restarting demo session, mark demo session as started before primary
    // profile starts initialization so browser context keyed services created
    // with the browser context (for example ExtensionService) can use
    // DemoSession::started().
    DemoSession::StartIfInDemoMode(
        g_browser_process->local_state(),
        g_browser_process->GetFeatures()->application_locale_storage(),
        g_browser_process->platform_part()->component_manager_ash());

    VLOG(1) << "Relaunching browser for user: " << account_id.Serialize()
            << " with hash: " << username_hash;
  }

#if BUILDFLAG(USE_CUPS)
  local_printer_ = std::make_unique<LocalPrinterImpl>(
      g_browser_process->GetFeatures()->application_locale_storage(),
      g_browser_process->shared_url_loader_factory());
#endif

  ash_web_ui_config_manager_ = std::make_unique<AshWebUIConfigManager>(
      g_browser_process->local_state(),
      g_browser_process->GetFeatures()->application_locale_storage(),
      // TODO(crbug.com/558489113): Revisit callback usage once lifetime is
      // resolved.
      base::BindRepeating([]() {
        metrics::MetricsService* metrics_service =
            g_browser_process->metrics_service();
        CHECK(metrics_service);
        return metrics_service;
      }),
      g_browser_process->variations_service(),
      g_browser_process->platform_part()->browser_policy_connector_ash(),
      g_browser_process->shared_url_loader_factory());
}

class GuestLanguageSetCallbackData {
 public:
  explicit GuestLanguageSetCallbackData(Profile* profile) : profile(profile) {}

  // Must match SwitchLanguageCallback type.
  static void Callback(
      const std::unique_ptr<GuestLanguageSetCallbackData>& self,
      const locale_util::LanguageSwitchResult& result);

  raw_ptr<Profile> profile;
};

// static
void GuestLanguageSetCallbackData::Callback(
    const std::unique_ptr<GuestLanguageSetCallbackData>& self,
    const locale_util::LanguageSwitchResult& result) {
  input_method::InputMethodManager* manager =
      input_method::InputMethodManager::Get();
  scoped_refptr<input_method::InputMethodManager::State> ime_state =
      manager->GetActiveIMEState();
  // For guest mode, we should always use the first login input methods.
  // This is to keep consistency with UserSessionManager::SetFirstLoginPrefs().
  // See crbug.com/40435445.
  std::vector<std::string> input_methods;
  const std::string loaded_locale =
      result.loaded_locale ? std::string(result.loaded_locale->tag_string())
                           : std::string();
  manager->GetInputMethodUtil()->GetFirstLoginInputMethodIds(
      loaded_locale, ime_state->GetCurrentInputMethod(), &input_methods);
  ime_state->ReplaceEnabledInputMethods(input_methods);

  // Active layout must be hardware "login layout".
  // The previous one must be "locale default layout".
  // First, enable all hardware input methods.
  input_methods = manager->GetInputMethodUtil()->GetHardwareInputMethodIds();
  for (const auto& input_method : input_methods) {
    ime_state->EnableInputMethod(input_method);
  }

  // Second, enable locale based input methods.
  const std::string locale_default_input_method =
      manager->GetInputMethodUtil()->GetLanguageDefaultInputMethodId(
          loaded_locale);
  if (!locale_default_input_method.empty()) {
    PrefService* user_prefs = self->profile->GetPrefs();
    user_prefs->SetString(ash::prefs::kLanguagePreviousInputMethod,
                          locale_default_input_method);
    ime_state->EnableInputMethod(locale_default_input_method);
  }

  // Finally, activate the first login input method.
  const std::vector<std::string>& login_input_methods =
      manager->GetInputMethodUtil()->GetHardwareLoginInputMethodIds();
  ime_state->ChangeInputMethod(login_input_methods[0],
                               false /* show_message */);
}

void SetGuestLocale(Profile* const profile) {
  std::unique_ptr<GuestLanguageSetCallbackData> data(
      new GuestLanguageSetCallbackData(profile));
  locale_util::SwitchLanguageCallback callback(
      base::BindOnce(&GuestLanguageSetCallbackData::Callback, std::move(data)));
  const user_manager::User* const user =
      ProfileHelper::Get()->GetUserByProfile(profile);
  UserSessionManager::GetInstance()->RespectLocalePreference(
      profile, user, std::move(callback));
}

void ChromeBrowserMainPartsAsh::PostProfileInit(Profile* profile,
                                                bool is_initial_profile) {
  // -- This used to be in ChromeBrowserMainParts::PreMainMessageLoopRun()
  // -- just after CreateProfile().

  if (is_initial_profile) {
    if (ProfileHelper::IsSigninProfile(profile)) {
      // Flush signin profile if it is just created (new device or after
      // recovery) to ensure it is correctly persisted.
      if (profile->IsNewProfile()) {
        BrowserContextFlusher::Get()->ScheduleFlush(profile);
      }

      ApplySigninProfileModifications(profile);
    } else {
      // Force loading of signin profile if it was not loaded before. It is
      // possible when we are restoring session or skipping login screen for
      // some other reason.
      ProfileHelper::GetSigninProfile();
    }

    ui::SetShowEmojiKeyboardCallback(base::BindRepeating(&EmojiUI::Show));

    BootTimesRecorder::Get()->OnChromeProcessStart(
        CHECK_DEREF(g_browser_process->local_state()));

    // Initialize an observer to update NetworkHandler's pref based services.
    network_pref_state_observer_ = std::make_unique<NetworkPrefStateObserver>(
        *g_browser_process->local_state());

    // Initialize an observer to update CrosBluetoothConfig's pref based
    // services.
    bluetooth_pref_state_observer_ =
        std::make_unique<BluetoothPrefStateObserver>(
            *g_browser_process->local_state());

    // Initialize the NetworkHealth aggregator.
    network_health::NetworkHealthManager::GetInstance();

    // Create cros_healthd data collector.
    cros_healthd_data_collector_ =
        std::make_unique<cros_healthd::internal::DataCollector>();

    // Create the service connection to CrosHealthd platform service instance.
    cros_healthd::ServiceConnection::GetInstance();

    // Initialize input methods.
    input_method::InputMethodManager* manager =
        input_method::InputMethodManager::Get();
    CHECK(manager);
    CHECK(user_session_manager_);
    manager->SetState(user_session_manager_->GetDefaultIMEState(profile));

    misconfigured_user_cleaner_ = std::make_unique<MisconfiguredUserCleaner>(
        g_browser_process->local_state(), ash::SessionController::Get());

    misconfigured_user_cleaner_->ScheduleCleanup();

    parent_access_service_ =
        std::make_unique<parent_access::ParentAccessService>(
            g_browser_process->local_state());

    // Enable Chrome OS USB detection before ChromeSessionManager::Initialize
    // so it observes the primary user session start.
    cros_usb_detector_ = std::make_unique<CrosUsbDetector>();

    g_browser_process->platform_part()->chrome_session_manager()->Initialize(
        g_browser_process->metrics_service(),
        g_browser_process->GetFeatures()->application_locale_storage(),
        g_browser_process->shared_url_loader_factory(),
        g_browser_process->platform_part()->component_manager_ash(),
        g_browser_process->platform_part()
            ->device_restriction_schedule_controller(),
        g_browser_process->platform_part()
            ->multi_user_sign_in_policy_controller(),
        g_browser_process->platform_part()->GetSystemClock(),
        g_browser_process->platform_part()->GetTimezoneResolverManager(),
        *base::CommandLine::ForCurrentProcess(), profile,
        is_integration_test());

    // Guest user profile is never initialized with locale settings,
    // so we need special handling for Guest session.
    if (user_manager::UserManager::Get()->IsLoggedInAsGuest()) {
      SetGuestLocale(profile);
    }

    renderer_freezer_ = std::make_unique<RendererFreezer>(
        std::make_unique<FreezerCgroupProcessManager>());

    power_metrics_reporter_ = std::make_unique<PowerMetricsReporter>(
        chromeos::PowerManagerClient::Get(), g_browser_process->local_state());

    suspend_perf_reporter_ = std::make_unique<SuspendPerfReporter>(
        chromeos::PowerManagerClient::Get());

    g_browser_process->platform_part()->InitializeAutomaticRebootManager();
    user_removal_manager::RemoveUsersIfNeeded(g_browser_process->local_state());

    // This observer cannot be created earlier because it requires the shell to
    // be available.
    idle_action_warning_observer_ =
        std::make_unique<IdleActionWarningObserver>();

    if (!user_manager::UserManager::Get()->IsLoggedInAsGuest()) {
      // Start watching for low disk space events to notify the user if it is
      // not a guest profile.
      low_disk_notification_ = std::make_unique<LowDiskNotification>();
    }

    gnubby_notification_ = std::make_unique<GnubbyNotification>();

    login_screen_extensions_storage_cleaner_ =
        std::make_unique<LoginScreenExtensionsStorageCleaner>();

    if (auto* lobster_controller = Shell::Get()->lobster_controller()) {
      lobster_client_factory_ =
          std::make_unique<LobsterClientFactoryImpl>(lobster_controller);
    }

    ash::ShillManagerClient::Get()->SetProperty(
        shill::kEnableRFC8925Property,
        base::Value(base::FeatureList::IsEnabled(features::kEnableRFC8925)),
        base::DoNothing(),
        base::BindOnce(ShillSetPropertyErrorCallback,
                       shill::kEnableRFC8925Property));

    // TODO(b/585059642): Remove setting
    // kEnableSingleCACertVerificationPhase1Property once shill no longer uses
    // it.
    ash::ShillManagerClient::Get()->SetProperty(
        shill::kEnableSingleCACertVerificationPhase1Property, base::Value(true),
        base::DoNothing(),
        base::BindOnce(ShillSetPropertyErrorCallback,
                       shill::kEnableSingleCACertVerificationPhase1Property));

    // TODO(b/585059642): Remove setting
    // kEnableSingleCACertVerificationPhase2Property once shill no longer uses
    // it.
    ash::ShillManagerClient::Get()->SetProperty(
        shill::kEnableSingleCACertVerificationPhase2Property, base::Value(true),
        base::DoNothing(),
        base::BindOnce(ShillSetPropertyErrorCallback,
                       shill::kEnableSingleCACertVerificationPhase2Property));

    // Notify patchpanel and shill about QoS feature enabled flag.
    // WiFi QoS is enabled by default for non-enterprise devices.
    const bool wifi_qos_enabled =
        !InstallAttributes::Get()->IsEnterpriseManaged();
    ash::PatchPanelClient::Get()->SetFeatureFlag(
        patchpanel::SetFeatureFlagRequest::WIFI_QOS, wifi_qos_enabled);
    ash::ShillManagerClient::Get()->SetProperty(
        shill::kEnableDHCPQoSProperty, base::Value(wifi_qos_enabled),
        base::DoNothing(),
        base::BindOnce(ShillSetPropertyErrorCallback,
                       shill::kEnableDHCPQoSProperty));
  }

  // Cache PIN availability 30 seconds after user profile initialization.
  if (BrowserContextHelper::Get()->GetUserByBrowserContext(profile) &&
      base::FeatureList::IsEnabled(
          password_manager::features::kDeviceReauthRefactor)) {
    content::GetUIThreadTaskRunner({base::TaskPriority::BEST_EFFORT})
        ->PostDelayedTask(
            FROM_HERE,
            base::BindOnce(
                &DeviceAuthAvailabilityCheckerChromeOS::CacheIfPinIsAvailable,
                std::make_unique<AuthenticatorChromeOS>()),
            kCachePinAvailabilityDelay);
  }

  ChromeBrowserMainPartsLinux::PostProfileInit(profile, is_initial_profile);
}

void ChromeBrowserMainPartsAsh::PreBrowserStart() {
  // -- This used to be in ChromeBrowserMainParts::PreMainMessageLoopRun()
  // -- just before MetricsService::LogNeedForCleanShutdown().

  // Start the external metrics service, which collects metrics from Chrome OS
  // and passes them to the browser process.
  external_metrics_ = new ExternalMetrics;
  external_metrics_->Start();

  // -- This used to be in ChromeBrowserMainParts::PreMainMessageLoopRun()
  // -- immediately after ChildProcess::WaitForDebugger().

  if (ui::ShouldDefaultToNaturalScroll()) {
    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        switches::kNaturalScrollDefault);
    system::InputDeviceSettings::Get()->SetTapToClick(true);
  }

  ChromeBrowserMainPartsLinux::PreBrowserStart();
}

void ChromeBrowserMainPartsAsh::PostBrowserStart() {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  report_controller_initializer_ =
      std::make_unique<ReportControllerInitializer>(
          g_browser_process->local_state(),
          g_browser_process->shared_url_loader_factory(),
          g_browser_process->platform_part()->browser_policy_connector_ash());
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

  // Construct a delegate to connect the accessibility component extensions and
  // AccessibilityEventRewriter.
  accessibility_event_rewriter_delegate_ =
      std::make_unique<AccessibilityEventRewriterDelegateImpl>();

  event_rewriter_delegate_ = std::make_unique<EventRewriterDelegateImpl>(
      Shell::Get()->activation_client());

  // Set up the EventRewriterController after ash itself has finished
  // initialization.
  auto* event_rewriter_controller = EventRewriterController::Get();
  event_rewriter_controller->Initialize(
      event_rewriter_delegate_.get(),
      accessibility_event_rewriter_delegate_.get());
  // `ShortcutInputHandler` and `ModifierKeyComboRecorder` are dependent on
  // `EventRewriterController`'s initialization.
  Shell::Get()->shortcut_input_handler()->Initialize();
  Shell::Get()->modifier_key_combo_recorder()->Initialize();
  Shell::Get()->rapid_key_sequence_recorder()->Initialize();

  // Enable the KeyboardDrivenEventRewriter if the OEM manifest flag is on.
  if (system::InputDeviceSettings::ForceKeyboardDrivenUINavigation(
          CHECK_DEREF(g_browser_process->local_state()))) {
    event_rewriter_controller->SetKeyboardDrivenEventRewriterEnabled(true);
  }

  // Add MagnificationManager as a pretarget handler after `Shell` is
  // initialized.
  Shell::Get()->AddPreTargetHandler(MagnificationManager::Get());

  // In classic ash must occur after `Shell` is initialized. Triggers a fetch of
  // the initial CrosSettings DeviceRebootOnShutdown policy.
  shutdown_policy_forwarder_ = std::make_unique<ShutdownPolicyForwarder>();

  smart_charging_manager_ = power::SmartChargingManager::CreateInstance();

  adaptive_screen_brightness_manager_ =
      power::ml::AdaptiveScreenBrightnessManager::CreateInstance();

  // MachineLearningDecisionServiceProvider needs to be created after
  // UserActivityController which depends on UserActivityDetector, not
  // available until PostBrowserStart.
  dbus_services_->CreateMachineLearningDecisionProvider();

  auto_screen_brightness_controller_ =
      std::make_unique<power::auto_screen_brightness::Controller>();

  // USB detection for ash notifications.
  ash_usb_detector_ = std::make_unique<AshUsbDetector>();
  content::GetUIThreadTaskRunner({base::TaskPriority::BEST_EFFORT})
      ->PostTask(FROM_HERE,
                 base::BindOnce(&AshUsbDetector::ConnectToDeviceManager,
                                base::Unretained(ash_usb_detector_.get())));

  fwupd_download_client_ = std::make_unique<FwupdDownloadClientImpl>();

  // The local_state pref may not be available at this stage of Chrome's
  // lifecycle, default to false for now. The actual state will be set in a
  // later initializer.
  PeripheralNotificationManager::Initialize(
      user_manager::UserManager::Get()->IsLoggedInAsGuest(),
      /*is_pcie_tunneling_allowed=*/false);
  Shell::Get()
      ->pcie_peripheral_notification_controller()
      ->OnPeripheralNotificationManagerInitialized();
  Shell::Get()
      ->usb_peripheral_notification_controller()
      ->OnPeripheralNotificationManagerInitialized();

  crostini_unsupported_action_notifier_ =
      std::make_unique<crostini::CrostiniUnsupportedActionNotifier>();

  mojo::PendingRemote<device::mojom::WakeLockProvider> wake_lock_provider;
  content::GetDeviceService().BindWakeLockProvider(
      wake_lock_provider.InitWithNewPipeAndPassReceiver());
  dark_resume_controller_ = std::make_unique<system::DarkResumeController>(
      std::move(wake_lock_provider));

  // The log controller reads the active user's directory off the UserManager,
  // so it has to be initialized after it, and after the shell.
  diagnostics::DiagnosticsLogController::Initialize();

  if (features::IsVideoConferenceEnabled()) {
    auto* vc_manager = ash::VideoConferenceManagerAsh::Get();

    // TODO(crbug.com/354710097): Move VCM client initialization to
    // ChromeBrowserMainExtraPartsAsh. This is currently not straightforward
    // because the clients have dependencies on other services that are also
    // initialized here in ChromeBrowserMainPartsAsh. Co-locating the clients
    // with their dependencies is the current design.
    video_conference_manager_client_ =
        std::make_unique<VideoConferenceManagerClientImpl>(vc_manager);
    vc_app_service_client_ =
        std::make_unique<VideoConferenceAppServiceClient>(vc_manager);
    vc_ash_feature_client_ =
        std::make_unique<VideoConferenceAshFeatureClient>(vc_manager);
  }

  apn_migrator_ = std::make_unique<ApnMigrator>(
      NetworkHandler::Get()->managed_cellular_pref_handler(),
      NetworkHandler::Get()->managed_network_configuration_handler(),
      NetworkHandler::Get()->network_state_handler());

  if (chromeos::features::IsMahiEnabled()) {
    mahi_web_contents_manager_ =
        std::make_unique<mahi::MahiWebContentsManagerImpl>();
  }

  ChromeBrowserMainPartsLinux::PostBrowserStart();
}

// Shut down services before the browser process, etc are destroyed.
// NOTE: This may get called without PreProfileInit() (or other
// PreMainMessageLoopRun sub-stages) getting called, so be careful with
// shutdown calls and test |pre_profile_init_called_| if necessary. See
// crbug.com/40511182 for details.
void ChromeBrowserMainPartsAsh::PostMainMessageLoopRun() {
  browser_shutdown::SetShutdownPhase(
      browser_shutdown::ShutdownPhase::kAshPreShell);

  // Cache while `MetricsService` is still active (before
  // `ChromeBrowserMainParts::PostMainMessageLoopRun()` calls
  // `MetricsService::Stop()`) so `kExitAtShutdownDone` activates in UMA before
  // `PostDestroyThreads()` runs.
  exit_at_shutdown_done_ = browser_shutdown::ShouldTerminateAtShutdownDone(
      is_integration_test(), result_code(),
      *base::CommandLine::ForCurrentProcess());

  video_conference_manager_client_.reset();

  apn_migrator_.reset();
  SystemProxyManager::Shutdown();
  report_controller_initializer_.reset();
  crostini_unsupported_action_notifier_.reset();
  carrier_lock_manager_.reset();

  BootTimesRecorder::Get()->AddLogoutTimeMarker("UIMessageLoopEnded",
                                                /*send_to_uma=*/false);

  // This must be shut down before |arc_service_launcher_|.
  if (pre_profile_init_called_) {
    NoteTakingHelper::Shutdown();
  }

  arc_service_launcher_->Shutdown();

  // Assistant has to shut down before voice interaction controller client to
  // correctly remove the observer.
  assistant_delegate_.reset();

  if (pre_profile_init_called_) {
    Shell::Get()->RemovePreTargetHandler(MagnificationManager::Get());
  }

  // Unregister CrosSettings observers before CrosSettings is destroyed.
  shutdown_policy_forwarder_.reset();

  // Destroy the application name notifier for Kiosk mode.
  if (pre_profile_init_called_) {
    KioskModeIdleAppNameNotification::Shutdown();
  }

  auth_parts_.reset();

  // Tell DeviceSettingsService to stop talking to session_manager. Do not
  // shutdown DeviceSettingsService yet, it might still be accessed by
  // BrowserPolicyConnector (owned by g_browser_process).
  DeviceSettingsService::Get()->StopProcessing();

  // Destroy the CrosUsb detector so it stops trying to reconnect to the
  // UsbDeviceManager
  cros_usb_detector_.reset();

  lobster_client_factory_.reset();

  // We should remove observers attached to D-Bus clients before
  // DBusThreadManager is shut down.
  network_pref_state_observer_.reset();
  suspend_perf_reporter_.reset();
  power_metrics_reporter_.reset();
  renderer_freezer_.reset();
  fast_transition_observer_.reset();
  network_throttling_observer_.reset();
  screen_locker_controller_.reset();
  user_adding_screen_.reset();
  low_disk_notification_.reset();
  smart_charging_manager_.reset();
  adaptive_screen_brightness_manager_.reset();
  auto_screen_brightness_controller_.reset();
  dark_resume_controller_.reset();
  lock_to_single_user_manager_.reset();
  gnubby_notification_.reset();
  login_screen_extensions_storage_cleaner_.reset();
  debugd_notification_handler_.reset();
  shortcut_mapping_pref_service_.reset();
  bluetooth_pref_state_observer_.reset();
  auth_events_recorder_.reset();

  // Detach D-Bus clients before DBusThreadManager is shut down.
  idle_action_warning_observer_.reset();

  if (chromeos::login_screen_extension_ui::UiHandler::Get(
          false /*can_create*/)) {
    chromeos::login_screen_extension_ui::UiHandler::Shutdown();
  }

  if (pre_profile_init_called_) {
    MagnificationManager::Shutdown();
    audio::GlobalSoundsManager::Shutdown();
  }
  system::StatisticsProvider::GetInstance()->Shutdown();

  DemoSession::ShutDownIfInitialized();

  // Inform |NetworkCertLoader| that it should not notify observers anymore.
  // TODO(crbug.com/41420425): Remove this when the root cause of the
  // crash is found.
  if (NetworkCertLoader::IsInitialized()) {
    NetworkCertLoader::Get()->set_is_shutting_down();
  }

  // Tear down BulkPrintersCalculators while we still have threads.
  bulk_printers_calculator_factory_.reset();

  CHECK(g_browser_process);
  CHECK(g_browser_process->platform_part());

  g_browser_process->platform_part()->chrome_session_manager()->Shutdown();

  // Let the UserManager unregister itself as an observer of the CrosSettings
  // singleton before it is destroyed. This also ensures that the UserManager
  // has no URLRequest pending (see http://crbug.com/41039243).
  g_browser_process->platform_part()->ShutdownUserManager();

  // Let the DeviceDisablingManager unregister itself as an observer of the
  // CrosSettings singleton before it is destroyed.
  g_browser_process->platform_part()->ShutdownDeviceDisablingManager();

  // `PostLogoutNotificationController` and
  // `UpcomingLogoutNotificationController` must be destroyed before
  // `ShutdownDeviceRestrictionScheduleController()`, before
  // `ChromeBrowserMainPartsLinux::PostMainMessageLoopRun()` destroys `Shell`
  // (`MessageCenter`), and before `ShutdownSessionManager()`.
  // `ShutdownDeviceRestrictionScheduleController()` must run after
  // `ShutdownDeviceDisablingManager()` and both notification controllers, which
  // observe it.
  restriction_schedule_post_logout_notification_controller_.reset();
  restriction_schedule_upcoming_logout_notification_controller_.reset();
  g_browser_process->platform_part()
      ->ShutdownDeviceRestrictionScheduleController();

  // Let the AutomaticRebootManager unregister itself as an observer of several
  // subsystems.
  g_browser_process->platform_part()->ShutdownAutomaticRebootManager();

  // Dependens on Profile, so needs to be destroyed before ProfileManager, which
  // happens in `ChromeBrowserMainPartsLinux::PostMainMessageLoopRun()` below.
  kiosk_controller_.reset();
  ambient_client_.reset();

  // Make sure that there is no pending URLRequests.
  if (user_session_manager_) {
    user_session_manager_->Shutdown();
  }

  // Give BrowserPolicyConnectorAsh a chance to unregister any observers
  // on services that are going to be deleted later but before its Shutdown()
  // is called.
  g_browser_process->platform_part()
      ->browser_policy_connector_ash()
      ->PreShutdown();

  // Shutdown the virtual keyboard UI before destroying `Shell` or the primary
  // profile.
  if (chrome_keyboard_controller_client_) {
    chrome_keyboard_controller_client_->Shutdown();
  }

  // Must occur before BrowserProcessImpl::StartTearDown() destroys the
  // ProfileManager.
  if (pre_profile_init_called_) {
    auto* primary_user = user_manager::UserManager::Get()->GetPrimaryUser();
    if (primary_user) {
      // During a login restart-to-apply-flags the primary profile may not be
      // loaded yet. See http://crbug.com/40263838
      auto* primary_profile = Profile::FromBrowserContext(
          BrowserContextHelper::Get()->GetBrowserContextByUser(primary_user));
      if (primary_profile) {
        // See startup_settings_cache::ReadAppLocale() comment.
        startup_settings_cache::WriteAppLocale(
            primary_profile->GetPrefs()->GetString(
                language::prefs::kApplicationLocale));
      }
    }
  }

#if BUILDFLAG(PLATFORM_CFM)
  // Cleanly shutdown all Chromebox For Meetings services before DBus and other
  // critical services are destroyed
  cfm::ShutdownCfmServices();
#endif  // BUILDFLAG(PLATFORM_CFM)

  // Cleans up dbus services depending on ash.
  dbus_services_->PreAshShutdown();

  // vc_app_service_client_ has to be destructed before PostMainMessageLoopRun.
  vc_app_service_client_.reset();
  vc_ash_feature_client_.reset();

  // This need to be called before `Shell` and |arc_service_launcher_| is
  // destroyed, and also before |ShutdownDBus()| is called (where
  // chromeos::PowerManagerClient is destroyed).
  doze_mode_power_status_scheduler_.reset();

  // Shut down OOMKillsMonitor before local_state() is destroyed in
  // ChromeBrowserMainPartsLinux::PostMainMessageLoopRun(). The singleton
  // holds a raw_ptr to PrefService that would otherwise dangle.
  memory::OOMKillsMonitor::GetInstance().Shutdown();

  // Unregister and destroy `system_client_cert_observer_` before
  // `ChromeBrowserMainPartsLinux::PostMainMessageLoopRun()` runs
  // `BrowserProcessImpl::StartTearDown()`, which destroys
  // `SystemNetworkContextManager` and `BrowserPolicyConnectorAsh`.
  if (system_client_cert_observer_) {
    if (SystemNetworkContextManager::HasInstance()) {
      SystemNetworkContextManager::GetInstance()
          ->SetDefaultURLLoaderNetworkObserverBinder(base::NullCallback());
    }
    system_client_cert_observer_.reset();
  }

  // NOTE: Closes ash and destroys `Shell`.
  browser_shutdown::SetShutdownPhase(
      browser_shutdown::ShutdownPhase::kAshShell);
  ChromeBrowserMainPartsLinux::PostMainMessageLoopRun();

  browser_shutdown::SetShutdownPhase(
      browser_shutdown::ShutdownPhase::kAshPostProfile);

  ash_web_ui_config_manager_.reset();

#if BUILDFLAG(USE_CUPS)
  local_printer_.reset();
#endif

  parent_access_service_.reset();

  // TokenHandleStore needs to outlive the Profile, which
  // is destroyed inside ChromeBrowserMainPartsLinux::PostMainMessageLoopRun().
  token_handle_store_factory_.reset();

  magic_boost_controller_.reset();

  g_browser_process->platform_part()->ShutdownAshProxyMonitor();

  chrome_keyboard_controller_client_.reset();

  // All ARC related modules should have been shut down by this point, so
  // destroy ARC.
  // Specifically, this should be done after Profile destruction run in
  // ChromeBrowserMainPartsLinux::PostMainMessageLoopRun().
  arc_service_launcher_.reset();
  // |arc_service_launcher_| uses SchedulerConfigurationManager.
  g_browser_process->platform_part()->ShutdownSchedulerConfigurationManager();

  user_login_permission_tracker_.reset();

  if (pre_profile_init_called_) {
    AccessibilityManager::Shutdown();
    input_method::Shutdown();
  }

  // Stops all in-flight OAuth2 token fetchers before the IO thread stops.
  DeviceOAuth2TokenServiceFactory::Shutdown();

  content::MediaCaptureDevices::GetInstance()->RemoveAllVideoCaptureObservers();

  camera_general_survey_handler_.reset();
  audio_survey_handler_.reset();
  // The `CrasAudioHandler` needs to outlive the `audio_survey_handler_.`
  // Shutdown after PostMainMessageLoopRun() which should destroy all observers.
  CrasAudioHandler::Shutdown();

  // Disconnect quirks from policy just before destroying the quirks manager.
  quirks_policy_controller_.reset();
  quirks::QuirksManager::Shutdown();

  bluetooth_log_controller_.reset();

  wifi_configuration_sync_service_provider_.reset();
  trusted_vault_service_provider_.reset();
  template_url_service_provider_.reset();
  sync_service_provider_.reset();
  supervised_user_service_provider_.reset();
  password_reuse_manager_provider_.reset();
  media_device_salt_service_provider_.reset();
  identity_manager_provider_.reset();
  history_service_provider_.reset();
  feature_engagement_tracker_provider_.reset();
  favicon_service_provider_.reset();
  desk_sync_service_provider_.reset();
  consent_auditor_provider_.reset();
  bookmark_model_provider_.reset();
  app_service_registry_.reset();
  services_customization_document_.reset();
  user_session_manager_.reset();

  g_browser_process->platform_part()->ShutdownSessionManager();
  // Ash needs to be closed before UserManager is destroyed.
  g_browser_process->platform_part()->DestroyUserManager();

  // Shutdown mojo service manager. This should be called before the
  // |mojo_ipc_support_| in |content::BrowserMainLoop| being reset. It is reset
  // after calling |PostMainMessageLoopRun()| and before calling
  // |PostDestroyThreads()|.
  mojo_service_manager_closer_.RunAndReset();

  browser_shutdown::SetShutdownPhase(
      browser_shutdown::ShutdownPhase::kStoppingThreads);
}

void ChromeBrowserMainPartsAsh::PostDestroyThreads() {
  browser_shutdown::SetShutdownPhase(
      browser_shutdown::ShutdownPhase::kPostDestroyThreads);

  network_change_manager_client_.reset();
  session_termination_manager_.reset();

  // The cert database initializer must be shut down before DBus services are
  // destroyed.
  system_token_certdb_initializer_.reset();

  arc_platform_support_.reset();

  // Destroy DBus services immediately after threads are stopped.
  dbus_services_.reset();

  // This has to be destroyed after DBusServices
  // (ComponentUpdaterServiceProvider).
  g_browser_process->platform_part()->ShutdownComponentManager();

  // BrowserController depends on GlobalFeatures and must be destroyed before
  // GlobalFeatures.
  browser_controller_.reset();

  const base::ElapsedTimer dbus_shutdown_timer;
  ShutdownDBus();
  base::UmaHistogramTimes("Shutdown.ChromeOS.DBusShutdownDuration",
                          dbus_shutdown_timer.Elapsed());

  // Destroy the SystemTokenCertDbStorage global instance which should outlive
  // NetworkCertLoader and |system_token_certdb_initializer_|.
  SystemTokenCertDbStorage::Shutdown();

  // TODO(crbug.com/498416395): Refactor PinBackend, destroy the singleton
  // object, and remove the Shutdown() method.
  quick_unlock::PinBackend::Shutdown();

  ChromeBrowserMainPartsLinux::PostDestroyThreads();

  // Shutdown these services after g_browser_process.
  InstallAttributes::Shutdown();
  DeviceSettingsService::Shutdown();
  attestation::AttestationFeatures::Shutdown();

  browser_shutdown::SetShutdownPhase(browser_shutdown::ShutdownPhase::kDone);

  if (exit_at_shutdown_done_) {
    browser_shutdown::RecordShutdownMetrics();
    RecordLogoutDone();
#if BUILDFLAG(IS_CHROMEOS_DEVICE)
    // Normal teardown deletes the crashpad ready file from `AtExitManager`.
    crash_reporter::DeleteCrashpadIsReadyFile();
#endif  // BUILDFLAG(IS_CHROMEOS_DEVICE)
    base::Process::TerminateCurrentProcessImmediately(
        content::RESULT_CODE_NORMAL_EXIT);
  }
}

}  //  namespace ash
