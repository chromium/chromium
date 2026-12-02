// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/web_app_command_scheduler.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/barrier_closure.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/web_applications/commands/app_migration_data_read_command.h"
#include "chrome/browser/web_applications/commands/app_update_data_read_command.h"
#include "chrome/browser/web_applications/commands/apply_manifest_migration_command.h"
#include "chrome/browser/web_applications/commands/apply_pending_manifest_update_command.h"
#include "chrome/browser/web_applications/commands/clear_browsing_data_command.h"
#include "chrome/browser/web_applications/commands/compute_app_size_command.h"
#include "chrome/browser/web_applications/commands/computed_app_size.h"
#include "chrome/browser/web_applications/commands/dedupe_install_urls_command.h"
#include "chrome/browser/web_applications/commands/external_app_resolution_command.h"
#include "chrome/browser/web_applications/commands/fetch_install_info_from_install_url_command.h"
#include "chrome/browser/web_applications/commands/fetch_installability_for_chrome_management.h"
#include "chrome/browser/web_applications/commands/fetch_manifest_and_install_command.h"
#include "chrome/browser/web_applications/commands/fetch_manifest_and_update_command.h"
#include "chrome/browser/web_applications/commands/garbage_collect_storage_partitions_command.h"
#include "chrome/browser/web_applications/commands/install_app_locally_command.h"
#include "chrome/browser/web_applications/commands/install_from_info_command.h"
#include "chrome/browser/web_applications/commands/install_from_sync_command.h"
#include "chrome/browser/web_applications/commands/install_migrate_to_app_command.h"
#include "chrome/browser/web_applications/commands/internal/callback_command.h"
#include "chrome/browser/web_applications/commands/launch_or_reparent_web_contents_into_app_command.h"
#include "chrome/browser/web_applications/commands/launch_web_app_command.h"
#include "chrome/browser/web_applications/commands/manifest_silent_update_command.h"
#include "chrome/browser/web_applications/commands/navigate_and_trigger_install_dialog_command.h"
#include "chrome/browser/web_applications/commands/os_integration_synchronize_command.h"
#include "chrome/browser/web_applications/commands/resolve_web_app_pending_migration_info_command.h"
#include "chrome/browser/web_applications/commands/run_on_os_login_command.h"
#include "chrome/browser/web_applications/commands/set_user_display_mode_command.h"
#include "chrome/browser/web_applications/commands/uninstall_all_user_installed_web_apps_command.h"
#include "chrome/browser/web_applications/commands/update_file_handler_command.h"
#include "chrome/browser/web_applications/commands/update_protocol_handler_approval_command.h"
#include "chrome/browser/web_applications/commands/update_validated_origin_associations_command.h"
#include "chrome/browser/web_applications/commands/web_app_icon_diagnostic_command.h"
#include "chrome/browser/web_applications/commands/web_app_install_from_migrate_from_field_command.h"
#include "chrome/browser/web_applications/commands/web_app_uninstall_command.h"
#include "chrome/browser/web_applications/commands/web_install_from_manifest_command.h"
#include "chrome/browser/web_applications/jobs/update_ignore_state.h"
#include "chrome/browser/web_applications/locks/all_apps_lock.h"
#include "chrome/browser/web_applications/locks/app_lock.h"
#include "chrome/browser/web_applications/locks/noop_lock.h"
#include "chrome/browser/web_applications/locks/shared_web_contents_lock.h"
#include "chrome/browser/web_applications/locks/shared_web_contents_with_app_lock.h"
#include "chrome/browser/web_applications/os_integration/os_integration_sub_manager.h"
#include "chrome/browser/web_applications/proto/web_app.pb.h"
#include "chrome/browser/web_applications/proto/web_app_install_state.pb.h"
#include "chrome/browser/web_applications/scheduler/apply_pending_manifest_update_result.h"
#include "chrome/browser/web_applications/scheduler/fetch_install_info_from_install_url_result.h"
#include "chrome/browser/web_applications/scheduler/manifest_silent_update_result.h"
#include "chrome/browser/web_applications/scheduler/update_validated_origin_associations_result.h"
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/browser/web_applications/web_app_chromeos_data.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_install_params.h"
#include "chrome/browser/web_applications/web_app_management_type.h"
#include "chrome/browser/web_applications/web_app_proto_utils.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_registry_update.h"
#include "chrome/browser/web_applications/web_app_sync_bridge.h"
#include "chrome/browser/web_applications/web_app_ui_manager.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "chrome/browser/web_applications/web_contents/web_app_data_retriever.h"
#include "chrome/browser/web_applications/web_contents/web_contents_manager.h"
#include "components/keep_alive_registry/keep_alive_registry.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/services/app_service/public/cpp/app_launch_params.h"
#include "components/services/app_service/public/cpp/app_launch_util.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "components/webapps/browser/installable/ml_install_operation_tracker.h"
#include "components/webapps/browser/web_contents/web_app_url_loader.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/web_applications/jobs/link_capturing.h"
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/web_applications/commands/rewrite_diy_icons_command.h"
#include "chrome/browser/web_applications/scheduler/rewrite_diy_icons_result.h"
#endif  // BUILDFLAG(IS_MAC)

namespace web_app {

WebAppCommandScheduler::WebAppCommandScheduler(Profile& profile)
    : profile_(profile) {}

WebAppCommandScheduler::~WebAppCommandScheduler() = default;

void WebAppCommandScheduler::SetProvider(base::PassKey<WebAppProvider>,
                                         WebAppProvider& provider) {
  provider_ = &provider;
}

void WebAppCommandScheduler::Shutdown() {
  is_in_shutdown_ = true;
}

void WebAppCommandScheduler::FetchManifestAndInstall(
    webapps::WebappInstallSource install_surface,
    base::WeakPtr<content::WebContents> contents,
    WebAppInstallDialogCallback dialog_callback,
    OnceInstallCallback callback,
    FallbackBehavior behavior,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<FetchManifestAndInstallCommand>(
          install_surface, std::move(contents), std::move(dialog_callback),
          std::move(callback), behavior, provider_->ui_manager().GetWeakPtr()),
      location);
}

void WebAppCommandScheduler::FetchInstallInfoFromInstallUrl(
    webapps::ManifestId manifest_id,
    GURL install_url,
    webapps::ManifestId parent_manifest_id,
    FetchInstallInfoFromInstallUrlCallback callback) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<FetchInstallInfoFromInstallUrlCommand>(
          std::move(manifest_id), std::move(install_url),
          std::move(parent_manifest_id), std::move(callback)));
}

void WebAppCommandScheduler::FetchInstallInfoFromInstallUrl(
    webapps::ManifestId manifest_id,
    GURL install_url,
    FetchInstallInfoFromInstallUrlCallback callback) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<FetchInstallInfoFromInstallUrlCommand>(
          std::move(manifest_id), std::move(install_url), std::nullopt,
          std::move(callback)));
}

void WebAppCommandScheduler::InstallFromInfoNoIntegrationForTesting(
    std::unique_ptr<WebAppInstallInfo> install_info,
    bool overwrite_existing_manifest_fields,
    webapps::WebappInstallSource install_surface,
    OnceInstallCallback install_callback,
    const base::Location& location) {
  CHECK_IS_TEST();
  WebAppInstallParams params;
  params.install_state = proto::InstallState::INSTALLED_WITHOUT_OS_INTEGRATION;
  params.add_to_applications_menu = false;
  params.add_to_desktop = false;
  params.add_to_quick_launch_bar = false;
  provider_->command_manager().ScheduleCommand(
      std::make_unique<InstallFromInfoCommand>(
          &profile_.get(), std::move(install_info),
          overwrite_existing_manifest_fields, install_surface,
          std::move(install_callback), params),
      location);
}

void WebAppCommandScheduler::InstallFromInfoWithParams(
    std::unique_ptr<WebAppInstallInfo> install_info,
    bool overwrite_existing_manifest_fields,
    webapps::WebappInstallSource install_surface,
    OnceInstallCallback install_callback,
    const WebAppInstallParams& install_params,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<InstallFromInfoCommand>(
          &profile_.get(), std::move(install_info),
          overwrite_existing_manifest_fields, install_surface,
          std::move(install_callback), install_params),
      location);
}

void WebAppCommandScheduler::InstallExternallyManagedApp(
    const ExternalInstallOptions& external_install_options,
    std::optional<webapps::AppId> installed_placeholder_app_id,
    ExternalAppResolutionCommand::InstalledCallback installed_callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<ExternalAppResolutionCommand>(
          *profile_, external_install_options,
          std::move(installed_placeholder_app_id),
          std::move(installed_callback)),
      location);
}

void WebAppCommandScheduler::PersistFileHandlersUserChoice(
    const webapps::AppId& app_id,
    bool allowed,
    base::OnceClosure callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      UpdateFileHandlerCommand::CreateForPersistUserChoice(app_id, allowed,
                                                           std::move(callback)),
      location);
}

void WebAppCommandScheduler::ScheduleManifestSilentUpdate(
    content::WebContents& contents,
    std::optional<base::Time> previous_time_for_silent_icon_update,
    ManifestSilentUpdateCallback callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<ManifestSilentUpdateCommand>(
          contents, previous_time_for_silent_icon_update, std::move(callback)),
      location);
}

void WebAppCommandScheduler::ScheduleApplyPendingManifestUpdate(
    const webapps::AppId& app_id,
    std::unique_ptr<ScopedKeepAlive> keep_alive,
    std::unique_ptr<ScopedProfileKeepAlive> profile_keep_alive,
    ApplyPendingManifestUpdateCompletedCallback callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<ApplyPendingManifestUpdateCommand>(
          app_id, std::move(keep_alive), std::move(profile_keep_alive),
          std::move(callback)),
      location);
}

void WebAppCommandScheduler::FetchInstallabilityForChromeManagement(
    const GURL& url,
    base::WeakPtr<content::WebContents> web_contents,
    FetchInstallabilityForChromeManagementCallback callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<web_app::FetchInstallabilityForChromeManagement>(
          url, web_contents,
          provider_->web_contents_manager().CreateUrlLoader(),
          provider_->web_contents_manager().CreateDataRetriever(),
          std::move(callback)),
      location);
}

void WebAppCommandScheduler::ScheduleNavigateAndTriggerInstallDialog(
    const GURL& install_url,
    const GURL& origin,
    bool is_renderer_initiated,
    NavigateAndTriggerInstallDialogCommandCallback callback,
    const base::Location& location) {
  // TODO(issuetracker.google.com/283034487): Pass the source in to this
  // function.
  provider_->command_manager().ScheduleCommand(
      std::make_unique<NavigateAndTriggerInstallDialogCommand>(
          install_url, origin, is_renderer_initiated,
          /*source=*/webapps::WebappInstallSource::CHROMEOS_HELP_APP,
          std::move(callback), provider_->ui_manager().GetWeakPtr(),
          std::make_unique<webapps::WebAppUrlLoader>(),
          std::make_unique<WebAppDataRetriever>(), &*profile_),
      location);
}

void WebAppCommandScheduler::LaunchOrReparentWebContentsIntoApp(
    const webapps::AppId& app_id,
    base::WeakPtr<content::WebContents> web_contents,
    base::OnceCallback<void(LaunchOrReparentResult)> callback,
    const base::Location& call_location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<LaunchOrReparentWebContentsIntoAppCommand>(
          app_id, web_contents, std::move(callback)),
      call_location);
}

void WebAppCommandScheduler::InstallFromSync(const WebApp& web_app,
                                             OnceInstallCallback callback,
                                             const base::Location& location) {
  CHECK(web_app.is_from_sync_and_pending_installation(),
        base::NotFatalUntil::M162);
  std::vector<apps::IconInfo> manifest_icon_infos =
      ParseAppIconInfos("InstallFromSyncManifestIcons",
                        web_app.sync_proto().icon_infos())
          .value_or(std::vector<apps::IconInfo>());
  std::vector<apps::IconInfo> trusted_icon_infos =
      ParseAppIconInfos("InstallFromSyncTrustedIcons",
                        web_app.sync_proto().trusted_icons())
          .value_or(std::vector<apps::IconInfo>());
  std::optional<SkColor> theme_color;
  if (web_app.sync_proto().has_theme_color()) {
    theme_color = web_app.sync_proto().theme_color();
  }
  std::optional<webapps::ManifestId> migrated_from_manifest_id;
  if (web_app.sync_proto().has_migrated_from_manifest_id()) {
    migrated_from_manifest_id = webapps::ManifestId::Create(
        GURL(web_app.sync_proto().migrated_from_manifest_id()));
  }
  InstallFromSyncCommand::Params params = InstallFromSyncCommand::Params(
      web_app.app_id(), web_app.manifest_id(), web_app.start_url(),
      web_app.sync_proto().name(), GURL(web_app.sync_proto().scope()),
      theme_color, web_app.user_display_mode(), manifest_icon_infos,
      trusted_icon_infos, migrated_from_manifest_id);
  provider_->command_manager().ScheduleCommand(
      std::make_unique<InstallFromSyncCommand>(&profile_.get(), params,
                                               std::move(callback)),
      location);
}

void WebAppCommandScheduler::RemoveInstallUrlMaybeUninstall(
    std::optional<webapps::AppId> app_id,
    WebAppManagement::Type install_source,
    const GURL& install_url,
    webapps::WebappUninstallSource uninstall_source,
    UninstallJob::Callback callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      WebAppUninstallCommand::CreateForRemoveInstallUrl(
          uninstall_source, *profile_, std::move(app_id), install_source,
          install_url, std::move(callback)),
      location);
}

void WebAppCommandScheduler::RemoveInstallManagementMaybeUninstall(
    const webapps::AppId& app_id,
    WebAppManagement::Type install_source,
    webapps::WebappUninstallSource uninstall_source,
    UninstallJob::Callback callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      WebAppUninstallCommand::CreateForRemoveInstallManagements(
          uninstall_source, *profile_, app_id, {install_source},
          std::move(callback)),
      location);
}

void WebAppCommandScheduler::RemoveUserUninstallableManagements(
    const webapps::AppId& app_id,
    webapps::WebappUninstallSource uninstall_source,
    UninstallJob::Callback callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      WebAppUninstallCommand::CreateForRemoveInstallManagements(
          uninstall_source, *profile_, app_id, kUserUninstallableSources,
          std::move(callback)),
      location);
}

void WebAppCommandScheduler::RemoveAllManagementTypesAndUninstall(
    base::PassKey<WebAppSyncBridge>,
    const webapps::AppId& app_id,
    webapps::WebappUninstallSource uninstall_source,
    UninstallJob::Callback callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      WebAppUninstallCommand::CreateForRemoveInstallManagements(
          uninstall_source, *profile_, app_id, WebAppManagementTypes::All(),
          std::move(callback)),
      location);
}

void WebAppCommandScheduler::UninstallAllUserInstalledWebApps(
    webapps::WebappUninstallSource uninstall_source,
    UninstallAllUserInstalledWebAppsCallback callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<UninstallAllUserInstalledWebAppsCommand>(
          uninstall_source, *profile_, std::move(callback)),
      location);
}

void WebAppCommandScheduler::SetRunOnOsLoginMode(
    const webapps::AppId& app_id,
    RunOnOsLoginMode login_mode,
    base::OnceClosure callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      RunOnOsLoginCommand::CreateForSetLoginMode(app_id, login_mode,
                                                 std::move(callback)),
      location);
}

void WebAppCommandScheduler::SyncRunOnOsLoginMode(
    const webapps::AppId& app_id,
    base::OnceClosure callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      RunOnOsLoginCommand::CreateForSyncLoginMode(app_id, std::move(callback)),
      location);
}

void WebAppCommandScheduler::UpdateProtocolHandlerUserApproval(
    const webapps::AppId& app_id,
    const std::string& protocol_scheme,
    ApiApprovalState approval_state,
    base::OnceClosure callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<UpdateProtocolHandlerApprovalCommand>(
          app_id, protocol_scheme, approval_state, std::move(callback)),
      location);
}

void WebAppCommandScheduler::RecordAppLaunch(const webapps::AppId& app_id,
                                             base::Time time,
                                             base::OnceClosure callback,
                                             const base::Location& location) {
  CHECK(!time.is_null());
  ++pending_launches_[app_id];
  RecordAppActivity(app_id, time, Activity::kLaunch,
                    base::BindOnce(&WebAppCommandScheduler::OnAppLaunchRecorded,
                                   weak_ptr_factory_.GetWeakPtr(), app_id)
                        .Then(std::move(callback)),
                    location);
}

void WebAppCommandScheduler::RecordAppBadging(const webapps::AppId& app_id,
                                              base::Time time,
                                              base::OnceClosure callback,
                                              const base::Location& location) {
  RecordAppActivity(app_id, time, Activity::kBadging, std::move(callback),
                    location);
}

void WebAppCommandScheduler::RecordAppActivity(const webapps::AppId& app_id,
                                               base::Time time,
                                               Activity activity,
                                               base::OnceClosure done,
                                               const base::Location& location) {
  if (IsShuttingDown() || !provider_->is_registry_ready()) {
    std::move(done).Run();
    return;
  }
  ScheduleCallback(
      activity == Activity::kLaunch ? "RecordAppLaunch" : "RecordAppBadging",
      AppLockDescription(app_id),
      base::BindOnce(
          [](const webapps::AppId& app_id, base::Time time, Activity activity,
             AppLock& lock, base::DictValue& debug_value) {
            debug_value.Set("app_id", app_id);
            if (!lock.registrar().AppMatches(
                    app_id, activity == Activity::kLaunch
                                ? WebAppFilter::IsAppSurfaceableToUser()
                                : WebAppFilter::DisplaysBadgeOnOs())) {
              return;
            }
            {
              ScopedRegistryUpdate update = lock.sync_bridge().BeginUpdate();
              WebApp* app = update->UpdateApp(app_id);
              if (activity == Activity::kLaunch) {
                app->SetLastLaunchTime(time);
              } else {
                app->SetLastBadgingTime(time);
              }
            }
            if (activity == Activity::kLaunch) {
              lock.registrar().NotifyWebAppLastLaunchTimeChanged(app_id, time);
            } else {
              lock.registrar().NotifyWebAppLastBadgingTimeChanged(app_id, time);
            }
          },
          app_id, time, activity),
      std::move(done), location);
}

bool WebAppCommandScheduler::HasPendingLaunch(
    const webapps::AppId& app_id) const {
  return pending_launches_.contains(app_id);
}

void WebAppCommandScheduler::OnAppLaunchRecorded(const webapps::AppId& app_id) {
  auto it = pending_launches_.find(app_id);
  CHECK(it != pending_launches_.end());
  if (--it->second == 0) {
    pending_launches_.erase(it);
  }
}

void WebAppCommandScheduler::ClearWebAppBrowsingData(
    const base::Time& begin_time,
    const base::Time& end_time,
    base::OnceClosure done,
    const base::Location& location) {
  provider_->scheduler().ScheduleCallback(
      "ClearWebAppBrowsingData", AllAppsLockDescription(),
      base::BindOnce(web_app::ClearWebAppBrowsingData, begin_time, end_time),
      std::move(done), location);
}

void WebAppCommandScheduler::SetAppIsDisabled(const webapps::AppId& app_id,
                                              bool is_disabled,
                                              base::OnceClosure callback,
                                              const base::Location& location) {
  provider_->scheduler().ScheduleCallback(
      "SetAppIsDisabled", AppLockDescription(app_id),
      base::BindOnce(
          [](const webapps::AppId& app_id, bool is_disabled,
             web_app::AppLock& lock, base::DictValue& debug_value) {
            if (!IsChromeOsDataMandatory()) {
              return;
            }
            const WebApp* app = lock.registrar().GetAppById(app_id);
            if (!app) {
              return;
            }
            std::optional<WebAppChromeOsData> data = app->chromeos_data();
            CHECK(data.has_value());
            if (data->is_disabled == is_disabled) {
              return;
            }
            data->is_disabled = is_disabled;
            {
              ScopedRegistryUpdate update = lock.sync_bridge().BeginUpdate();
              update->UpdateApp(app_id)->SetWebAppChromeOsData(std::move(data));
            }
            lock.registrar().NotifyWebAppDisabledStateChanged(app_id,
                                                              is_disabled);
          },
          app_id, is_disabled),
      std::move(callback), location);
}

void WebAppCommandScheduler::ComputeAppSize(
    const webapps::AppId& app_id,
    base::OnceCallback<void(std::optional<ComputedAppSizeWithOrigin>)>
        callback) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<ComputeAppSizeCommand>(app_id, &profile_.get(),
                                              std::move(callback)));
}

void WebAppCommandScheduler::LaunchAppFromCommandLine(
    const webapps::AppId& app_id,
    const base::CommandLine& command_line,
    const base::FilePath& current_directory,
    const std::optional<GURL>& protocol_handler_launch_url,
    const std::optional<GURL>& file_launch_url,
    const std::vector<base::FilePath>& launch_files,
    LaunchWebAppCallback callback,
    const base::Location& location) {
  LaunchApp(WebAppUiManager::CreateAppLaunchParamsWithoutWindowConfig(
                app_id, command_line, current_directory,
                protocol_handler_launch_url, file_launch_url, launch_files),
            LaunchWebAppWindowSetting::kOverrideWithWebAppConfig,
            std::move(callback), location);
}

void WebAppCommandScheduler::LaunchApp(const webapps::AppId& app_id,
                                       const std::optional<GURL>& url,
                                       LaunchWebAppCallback callback,
                                       apps::LaunchSource launch_source,
                                       const base::Location& location) {
  CHECK(!url || url->is_valid());
  apps::AppLaunchParams params(
      app_id, apps::LaunchContainer::kLaunchContainerNone,
      ui::mojom::WindowOpenDisposition::kUnknown, launch_source);
  params.override_url = url.value_or(GURL());

  LaunchApp(std::move(params),
            LaunchWebAppWindowSetting::kOverrideWithWebAppConfig,
            std::move(callback), location);
}

void WebAppCommandScheduler::LaunchAppWithCustomParams(
    apps::AppLaunchParams params,
    LaunchWebAppCallback callback,
    const base::Location& location) {
  LaunchApp(std::move(params), LaunchWebAppWindowSetting::kUseLaunchParams,
            std::move(callback), location);
}

void WebAppCommandScheduler::InstallAppLocally(const webapps::AppId& app_id,
                                               base::OnceClosure callback,
                                               const base::Location& location) {
  // Disallow InstallAppLocally to install sync apps if web app installs are not
  // allowed via policy.
  if (!web_app::IsWebAppInstallByUserPolicyEnabled(&profile_.get())) {
    return;
  }

  provider_->command_manager().ScheduleCommand(
      std::make_unique<InstallAppLocallyCommand>(app_id, std::move(callback)),
      location);
}

void WebAppCommandScheduler::SynchronizeOsIntegration(
    const webapps::AppId& app_id,
    base::OnceClosure synchronize_callback,
    std::optional<SynchronizeOsOptions> synchronize_options,
    bool upgrade_to_fully_installed_if_installed,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<OsIntegrationSynchronizeCommand>(
          app_id, synchronize_options, upgrade_to_fully_installed_if_installed,
          std::move(synchronize_callback)),
      location);
}

void WebAppCommandScheduler::SetUserDisplayMode(
    const webapps::AppId& app_id,
    mojom::UserDisplayMode user_display_mode,
    base::OnceClosure callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<SetUserDisplayModeCommand>(app_id, user_display_mode,
                                                  std::move(callback)),
      location);
}

#if BUILDFLAG(IS_MAC)
void WebAppCommandScheduler::RewriteDiyIcons(const webapps::AppId& app_id,
                                             RewriteIconResultCallback callback,
                                             const base::Location& from_here) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<RewriteDiyIconsCommand>(app_id, std::move(callback)),
      from_here);
}
#endif  // BUILDFLAG(IS_MAC)

void WebAppCommandScheduler::ScheduleDedupeInstallUrls(
    base::OnceClosure callback,
    const base::Location& location) {
  base::UmaHistogramCounts100("WebApp.DedupeInstallUrls.SessionRunCount",
                              ++dedupe_install_urls_run_count_);

  provider_->command_manager().ScheduleCommand(
      std::make_unique<DedupeInstallUrlsCommand>(profile_.get(),
                                                 std::move(callback)),
      location);
}

void WebAppCommandScheduler::SetAppCapturesSupportedLinksDisableOverlapping(
    const webapps::AppId app_id,
    bool set_to_preferred,
    base::OnceClosure done,
    const base::Location& location) {
#if BUILDFLAG(IS_CHROMEOS)
  NOTREACHED() << "Preferred apps in ChromeOS are implemented in AppService";
#else
  ScheduleCallback(
      "SetAppCapturesSupporedLinks", AllAppsLockDescription(),
      base::BindOnce(::web_app::SetAppCapturesSupportedLinksDisableOverlapping,
                     app_id, set_to_preferred),
      std::move(done), location);
#endif
}

#if BUILDFLAG(IS_CHROMEOS)
void WebAppCommandScheduler::SetUserLinkCapturingChoiceOnChromeOs(
    const webapps::AppId& app_id,
    bool open_in_app,
    base::OnceClosure done,
    const base::Location& location) {
  CHECK(!app_id.empty());
  ScheduleCallback(
      "SetUserLinkCapturingChoiceOnChromeOs", AppLockDescription(app_id),
      base::BindOnce(
          [](const webapps::AppId& app_id, bool open_in_app, AppLock& lock,
             base::DictValue& debug_value) {
            debug_value.Set("app_id", app_id);
            debug_value.Set("open_in_app", open_in_app);
            // App Service publishes apps in both installed states as ready,
            // so the user can make a choice for both.
            if (!lock.registrar().IsInstallState(
                    app_id,
                    {proto::InstallState::INSTALLED_WITH_OS_INTEGRATION,
                     proto::InstallState::INSTALLED_WITHOUT_OS_INTEGRATION})) {
              debug_value.Set("result", "App not installed.");
              return;
            }
            if (lock.registrar().IsSystemApp(app_id)) {
              debug_value.Set("result", "System web app.");
              return;
            }
            ScopedRegistryUpdate update = lock.sync_bridge().BeginUpdate();
            update->UpdateApp(app_id)->SetLinkCapturingUserPreference(
                open_in_app
                    ? proto::NAVIGATION_CAPTURING_PREFERENCE_CAPTURE
                    : proto::NAVIGATION_CAPTURING_PREFERENCE_DO_NOT_CAPTURE);
            debug_value.Set("result", "Recorded.");
          },
          app_id, open_in_app),
      std::move(done), location);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

void WebAppCommandScheduler::RunIconDiagnosticsForApp(
    const webapps::AppId& app_id,
    WebAppIconDiagnosticResultCallback result_callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<WebAppIconDiagnosticCommand>(&profile_.get(), app_id,
                                                    std::move(result_callback)),
      location);
}

void WebAppCommandScheduler::InstallAppFromManifest(
    blink::Manifest manifest,
    const GURL& manifest_url,
    base::WeakPtr<content::WebContents> initiating_web_contents,
    base::WeakPtr<content::Page> initiating_page,
    const GURL& requesting_page_url,
    WebAppInstallDialogCallback dialog_callback,
    WebInstallFromManifestCommandCallback installed_callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<WebInstallFromManifestCommand>(
          profile_.get(), std::move(manifest), manifest_url,
          std::move(initiating_web_contents), std::move(initiating_page),
          requesting_page_url, std::move(dialog_callback),
          std::move(installed_callback)),
      location);
}

void WebAppCommandScheduler::FetchManifestAndUpdate(
    const GURL& install_url,
    const webapps::ManifestId& manifest_id,
    std::optional<base::Time> previous_time_for_silent_icon_update,
    bool force_trusted_silent_update,
    FetchManifestAndUpdateCallback callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<FetchManifestAndUpdateCommand>(
          install_url, manifest_id, previous_time_for_silent_icon_update,
          force_trusted_silent_update, std::move(callback)),
      location);
}

base::WeakPtr<WebAppCommandScheduler> WebAppCommandScheduler::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void WebAppCommandScheduler::GetAllAppsForFilter(
    const WebAppFilter& filter,
    base::OnceCallback<void(std::vector<webapps::AppId>)> callback) {
  if (IsShuttingDown()) {
    std::move(callback).Run({});
    return;
  }

  provider_->scheduler().ScheduleCallbackWithResult(
      "GetAllAppsForFilter", AllAppsLockDescription(),
      base::BindOnce(
          [](const WebAppFilter& filter, AllAppsLock& lock,
             base::DictValue& debug_value) {
            // `filter` automatically excludes some things like stubs and
            // uninstalling apps.
            return lock.registrar().GetAppIds(filter);
          },
          filter),
      /*on_complete=*/std::move(callback),
      /*arg_for_shutdown=*/std::vector<webapps::AppId>());
}

void WebAppCommandScheduler::SynchronizeOsIntegrationForAllApps(
    const WebAppFilter& filter,
    base::OnceClosure callback) {
  if (IsShuttingDown()) {
    std::move(callback).Run();
    return;
  }

  auto synchronize_apps = base::BindOnce(
      [](base::WeakPtr<WebAppCommandScheduler> scheduler,
         base::OnceClosure final_callback,
         std::vector<webapps::AppId> app_ids) {
        if (app_ids.empty()) {
          std::move(final_callback).Run();
          return;
        }

        base::RepeatingClosure barrier =
            base::BarrierClosure(app_ids.size(), std::move(final_callback));

        for (const auto& app_id : app_ids) {
          // TODO(crbug.com/436584118): Add an option to pass WebAppFilter in
          // `synchronize_options`.
          scheduler->SynchronizeOsIntegration(app_id, barrier,
                                              /*synchronize_options=*/
                                              std::nullopt);
        }
      },
      weak_ptr_factory_.GetWeakPtr(), std::move(callback));

  GetAllAppsForFilter(filter, std::move(synchronize_apps));
}

void WebAppCommandScheduler::ReadAppUpdateDataFromDisk(
    const webapps::AppId& app_id,
    base::OnceCallback<void(std::optional<WebAppIdentityUpdate>)> callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<AppUpdateDataReadCommand>(app_id, &profile_.get(),
                                                 std::move(callback)),
      location);
}

void WebAppCommandScheduler::ReadAppMigrationDataFromDisk(
    const webapps::AppId& old_app_id,
    const webapps::AppId& new_app_id,
    bool is_forced_migration_on_startup,
    base::OnceCallback<void(std::optional<WebAppIdentityUpdate>)> callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<AppMigrationDataReadCommand>(
          old_app_id, new_app_id, is_forced_migration_on_startup,
          std::move(callback)),
      location);
}

void WebAppCommandScheduler::MarkAppPendingUpdateAsIgnored(
    const webapps::AppId& app_id,
    base::OnceClosure done,
    const base::Location& location) {
  ScheduleCallback(
      "MarkAppPendingUpdateAsIgnored", AppLockDescription(app_id),
      base::BindOnce(::web_app::SetWebAppPendingUpdateAsIgnored,
                     base::PassKey<WebAppCommandScheduler>(), app_id),
      std::move(done), location);
}

void WebAppCommandScheduler::MarkAppPendingMigrationAsIgnored(
    const webapps::AppId& app_id,
    base::OnceClosure done,
    const base::Location& location) {
  ScheduleCallback(
      "MarkAppPendingMigrationAsIgnored", AppLockDescription(app_id),
      base::BindOnce(::web_app::SetWebAppPendingMigrationAsIgnored,
                     base::PassKey<WebAppCommandScheduler>(), app_id),
      std::move(done), location);
}

void WebAppCommandScheduler::ScheduleResolveWebAppPendingMigrationInfo(
    base::OnceClosure callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<ResolveWebAppPendingMigrationInfoCommand>(
          std::move(callback)),
      location);
}

void WebAppCommandScheduler::UpdateValidatedOriginAssociations(
    const webapps::AppId& app_id,
    base::OnceCallback<void(UpdateValidatedOriginAssociationsResult)> callback,
    bool revalidate_migration_destination,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<UpdateValidatedOriginAssociationsCommand>(
          app_id, std::move(callback), revalidate_migration_destination),
      location);
}

void WebAppCommandScheduler::ScheduleWebAppInstallFromMigrateFromField(
    base::WeakPtr<content::WebContents> web_contents,
    blink::Manifest manifest,
    WebAppInstallFromMigrateFromFieldCallback callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<WebAppInstallFromMigrateFromFieldCommand>(
          web_contents, std::move(manifest), std::move(callback)),
      location);
}

void WebAppCommandScheduler::ScheduleInstallMigrateToApp(
    const webapps::ManifestId& source_manifest_id,
    const webapps::ManifestId& target_manifest_id,
    const GURL& target_install_url,
    InstallMigrateToAppResultCallback callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<InstallMigrateToAppCommand>(
          source_manifest_id, target_manifest_id, target_install_url,
          &*profile_, std::move(callback)),
      location);
}

void WebAppCommandScheduler::ApplyManifestMigration(
    const webapps::AppId& source_app_id,
    const webapps::AppId& destination_app_id,
    const MigrationBehavior migration_behavior,
    std::unique_ptr<ScopedKeepAlive> keep_alive,
    std::unique_ptr<ScopedProfileKeepAlive> profile_keep_alive,
    ApplyManifestMigrationResultCallback callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<ApplyManifestMigrationCommand>(
          source_app_id, destination_app_id, migration_behavior,
          &profile_.get(), std::move(keep_alive), std::move(profile_keep_alive),
          std::move(callback)),
      location);
}

void WebAppCommandScheduler::GarbageCollectStoragePartitions(
    base::OnceClosure callback,
    const base::Location& location) {
  provider_->command_manager().ScheduleCommand(
      std::make_unique<GarbageCollectStoragePartitionsCommand>(
          &profile_.get(), base::DoNothing()));
}

void WebAppCommandScheduler::LaunchApp(apps::AppLaunchParams params,
                                       LaunchWebAppWindowSetting option,
                                       LaunchWebAppCallback callback,
                                       const base::Location& location) {
  // Note: Handle the shutdown here, as we have to catch when KeepAlives cannot
  // be created.
  if (IsShuttingDown()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), nullptr, nullptr,
                                  apps::LaunchContainer::kLaunchContainerNone));
    return;
  }
  // Off the record profiles cannot be 'kept alive'.
  std::unique_ptr<ScopedProfileKeepAlive> profile_keep_alive =
      profile_->IsOffTheRecord()
          ? nullptr
          : std::make_unique<ScopedProfileKeepAlive>(
                &profile_.get(), ProfileKeepAliveOrigin::kAppWindow);
  std::unique_ptr<ScopedKeepAlive> browser_keep_alive =
      std::make_unique<ScopedKeepAlive>(KeepAliveOrigin::WEB_APP_LAUNCH,
                                        KeepAliveRestartOption::ENABLED);

  auto launch_with_keep_alives =
      base::BindOnce(&WebAppCommandScheduler::LaunchAppWithKeepAlives,
                     weak_ptr_factory_.GetWeakPtr(), std::move(params), option,
                     std::move(callback), std::move(profile_keep_alive),
                     std::move(browser_keep_alive), location);
  // Because we are accessing the WebAppUiManager, we should wait until the
  // provider has started to actually create the command.
  if (!provider_->is_registry_ready()) {
    provider_->on_registry_ready().Post(FROM_HERE,
                                        std::move(launch_with_keep_alives));
    return;
  }
  std::move(launch_with_keep_alives).Run();
}

void WebAppCommandScheduler::LaunchAppWithKeepAlives(
    apps::AppLaunchParams params,
    LaunchWebAppWindowSetting launch_setting,
    LaunchWebAppCallback callback,
    std::unique_ptr<ScopedProfileKeepAlive> profile_keep_alive,
    std::unique_ptr<ScopedKeepAlive> browser_keep_alive,
    const base::Location& location) {
  // TODO(crbug.com/crbug.com/506131577): `WebAppProvider::on_registry_ready()`
  // may fire in the case database reads fail, `WebAppProvider` is not
  // initialized and `WebAppProvider::is_registry_ready()` reports false. Either
  // `on_registry_ready()` should be renamed to indicate it is independent of
  // init success or better error handling is implemented.
  if (!provider_->is_registry_ready()) {
    std::move(callback).Run(nullptr, nullptr,
                            apps::LaunchContainer::kLaunchContainerNone);
    return;
  }

  // Decorate the callback to ensure the keep alives are kept alive during the
  // execution of the launch.
  callback = std::move(callback).Then(base::BindOnce(
      [](std::unique_ptr<ScopedProfileKeepAlive> profile_keep_alive,
         std::unique_ptr<ScopedKeepAlive> browser_keep_alive) {},
      std::move(profile_keep_alive), std::move(browser_keep_alive)));

  provider_->command_manager().ScheduleCommand(
      std::make_unique<LaunchWebAppCommand>(&profile_.get(), provider_.get(),
                                            std::move(params), launch_setting,
                                            std::move(callback)),
      location);
}

bool WebAppCommandScheduler::IsShuttingDown() const {
  return is_in_shutdown_ ||
         KeepAliveRegistry::GetInstance()->IsShuttingDown() ||
         profile_->ShutdownStarted();
}

}  // namespace web_app
