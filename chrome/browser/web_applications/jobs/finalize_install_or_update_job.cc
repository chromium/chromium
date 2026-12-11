// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/jobs/finalize_install_or_update_job.h"

#include <map>
#include <utility>

#include "ash/constants/web_app_id_constants.h"
#include "base/barrier_callback.h"
#include "base/check_is_test.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/web_applications/commands/web_app_uninstall_command.h"
#include "chrome/browser/web_applications/jobs/uninstall/remove_install_source_job.h"
#include "chrome/browser/web_applications/jobs/uninstall/remove_install_url_job.h"
#include "chrome/browser/web_applications/jobs/uninstall/remove_web_app_job.h"
#include "chrome/browser/web_applications/model/app_installed_by.h"
#include "chrome/browser/web_applications/model/integrity_block_data.h"
#include "chrome/browser/web_applications/mojom/user_display_mode.mojom.h"
#include "chrome/browser/web_applications/os_integration/os_integration_manager.h"
#include "chrome/browser/web_applications/os_integration/web_app_shortcuts_menu.h"
#include "chrome/browser/web_applications/policy/web_app_policy_manager.h"
#include "chrome/browser/web_applications/proto/web_app.equal.h"
#include "chrome/browser/web_applications/proto/web_app_install_state.pb.h"
#include "chrome/browser/web_applications/scope_extension_info.h"
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_icon_generator.h"
#include "chrome/browser/web_applications/web_app_icon_manager.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_install_manager.h"
#include "chrome/browser/web_applications/web_app_install_utils.h"
#include "chrome/browser/web_applications/web_app_management_type.h"
#include "chrome/browser/web_applications/web_app_origin_association_manager.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_registry_update.h"
#include "chrome/browser/web_applications/web_app_scope.h"
#include "chrome/browser/web_applications/web_app_sync_bridge.h"
#include "chrome/browser/web_applications/web_app_translation_manager.h"
#include "chrome/browser/web_applications/web_app_ui_manager.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/sync/base/time.h"
#include "components/sync/protocol/web_app_specifics.pb.h"
#include "components/webapps/browser/uninstall_result_code.h"
#include "components/webapps/browser/web_app_url_config.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/browser_thread.h"
#include "third_party/skia/include/core/SkColor.h"
#include "url/origin.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/ash/experiences/system_web_apps/types/system_web_app_data.h"
#endif

#if BUILDFLAG(IS_LINUX)
#include "base/types/expected.h"
#include "chrome/browser/web_applications/os_integration/dynamic_launcher_portal.h"
#include "chrome/browser/web_applications/os_integration/web_app_shortcut_linux.h"
#endif  // BUILDFLAG(IS_LINUX)

namespace web_app {

// Overwrite the user display mode if the install source indicates a
// user-initiated installation
bool ShouldInstallOverwriteUserDisplayMode(
    webapps::WebappInstallSource source) {
  using InstallSource = webapps::WebappInstallSource;
  switch (source) {
    case InstallSource::MENU_BROWSER_TAB:
    case InstallSource::MENU_CUSTOM_TAB:
    case InstallSource::AUTOMATIC_PROMPT_BROWSER_TAB:
    case InstallSource::AUTOMATIC_PROMPT_CUSTOM_TAB:
    case InstallSource::API_BROWSER_TAB:
    case InstallSource::API_CUSTOM_TAB:
    case InstallSource::AMBIENT_BADGE_BROWSER_TAB:
    case InstallSource::AMBIENT_BADGE_CUSTOM_TAB:
    case InstallSource::RICH_INSTALL_UI_WEBLAYER:
    case InstallSource::ARC:
    case InstallSource::CHROME_SERVICE:
    case InstallSource::ML_PROMOTION:
    case InstallSource::OMNIBOX_INSTALL_ICON:
    case InstallSource::MENU_CREATE_SHORTCUT:
    case InstallSource::PROFILE_MENU:
    case InstallSource::ALMANAC_INSTALL_APP_URI:
    case InstallSource::WEBAPK_RESTORE:
    case InstallSource::OOBE_APP_RECOMMENDATIONS:
    case InstallSource::WEB_INSTALL:
    case InstallSource::CHROMEOS_HELP_APP:
      return true;
    case InstallSource::DEVTOOLS:
    case InstallSource::MANAGEMENT_API:
    case InstallSource::INTERNAL_DEFAULT:
    case InstallSource::IWA_DEV_UI:
    case InstallSource::IWA_DEV_COMMAND_LINE:
    case InstallSource::IWA_GRAPHICAL_INSTALLER:
    case InstallSource::IWA_EXTERNAL_POLICY:
    case InstallSource::IWA_SHIMLESS_RMA:
    case InstallSource::EXTERNAL_DEFAULT:
    case InstallSource::EXTERNAL_POLICY:
    case InstallSource::EXTERNAL_LOCK_SCREEN:
    case InstallSource::SYSTEM_DEFAULT:
    case InstallSource::SYNC:
    case InstallSource::SUB_APP:
    case InstallSource::KIOSK:
    case InstallSource::PRELOADED_OEM:
    case InstallSource::PRELOADED_DEFAULT:
    case InstallSource::MICROSOFT_365_SETUP:
    case InstallSource::MIGRATION:
      return false;
  }
}

FinalizeJobOptions::FinalizeJobOptions(
    webapps::WebappInstallSource install_surface)
    : source(ConvertInstallSurfaceToWebAppSource(install_surface)),
      install_surface(install_surface) {}

FinalizeJobOptions::~FinalizeJobOptions() = default;

FinalizeJobOptions::FinalizeJobOptions(const FinalizeJobOptions&) = default;

std::optional<ApiApprovalState> AdjustFileHandlerUserApproval(
    const WebAppRegistrar& registrar,
    base::optional_ref<const WebApp> existing_app,
    const WebApp& new_app) {
  // Reset the previously obtained file handler approval if the new app's file
  // handlers form a superset of the existing (approved) file handlers.
  // Force-installed IWAs are exempt from this rule.
  if (existing_app &&
      existing_app->file_handler_approval_state() ==
          ApiApprovalState::kAllowed &&
      !registrar.AppMatches(new_app.app_id(),
                            WebAppFilter::PolicyInstalledIsolatedWebApp()) &&
      !AreNewFileHandlersASubsetOfOld(existing_app->file_handlers(),
                                      new_app.file_handlers())) {
    return ApiApprovalState::kRequiresPrompt;
  }

  // Isolated sub-apps inherit the force installed parent app's file handler
  // approval.
  if (new_app.parent_app_id() &&
      registrar.AppMatches(*new_app.parent_app_id(),
                           WebAppFilter::PolicyInstalledIsolatedWebApp())) {
    return registrar.GetAppFileHandlerUserApprovalState(
        *new_app.parent_app_id());
  }

  // First-time IWA installations gain a file handler approval; the user can
  // reset it in settings.
  if (!existing_app &&
      new_app.GetSources().Has(WebAppManagement::Type::kIwaPolicy)) {
    return ApiApprovalState::kAllowed;
  }

  return std::nullopt;
}

bool FinalizeInstallOrUpdateJob::SubAppScopeOverlapWithParentOrSibling(
    const WebApp* existing_web_app) {
  const WebApp* parent_app =
      existing_web_app->parent_app_id()
          ? registrar().GetAppById(*existing_web_app->parent_app_id())
          : nullptr;
  if (!parent_app) {
    return false;
  }

  auto parent_scope = parent_app->GetScope();
  if (IsInScope(parent_scope.scope(), web_app_info_.scope)) {
    return true;
  }

  auto scopes_overlap = [&](const GURL& other_scope) {
    return IsInScope(web_app_info_.scope, other_scope) ||
           IsInScope(other_scope, web_app_info_.scope);
  };

  for (const webapps::AppId& installed_id :
       registrar().GetAllSubAppIds(parent_app->app_id())) {
    if (installed_id == existing_web_app->app_id()) {
      continue;
    }
    if (scopes_overlap(registrar().GetAppScope(installed_id))) {
      return true;
    }
  }
  return false;
}

#if BUILDFLAG(IS_CHROMEOS)
// When web apps are added to sync on ChromeOS the value of
// user_display_mode_default should be set in certain cases to avoid poor sync
// install states on pre-M122 devices and non-CrOS devices with particular web
// apps.
// See switch for specific cases being mitigated against.
// See go/udm-desync#bookmark=id.cg753kjyrruo for design doc.
// TODO(crbug.com/320771282): Add automated tests.
void ApplyUserDisplayModeSyncMitigations(const FinalizeJobOptions& options,
                                         WebApp& web_app) {
  if (FinalizeInstallOrUpdateJob::
          DisableUserDisplayModeSyncMitigationsForTesting()) {
    return;
  }

  // Guaranteed by EnsureAppsHaveUserDisplayModeForCurrentPlatform().
  CHECK(web_app.sync_proto().has_user_display_mode_cros());

  // Don't mitigate installations from sync, this is only for installs that will
  // be newly uploaded to sync.
  if (options.install_surface == webapps::WebappInstallSource::SYNC) {
    return;
  }

  // Only mitigate if web app is being added to sync.
  if (options.source != WebAppManagement::Type::kSync) {
    return;
  }

  // Don't override existing default-platform value.
  if (web_app.sync_proto().has_user_display_mode_default()) {
    return;
  }

  switch (web_app.sync_proto().user_display_mode_cros()) {
    case sync_pb::WebAppSpecifics_UserDisplayMode_BROWSER:
      // Pre-M122 CrOS devices use the user_display_mode_default sync field
      // instead of user_display_mode_cros. If user_display_mode_default is ever
      // unset they will fallback to using kStandalone even if
      // user_display_mode_cros is set to kBrowser. This mitigation ensures
      // user_display_mode_default is set to kBrowser for these devices. Example
      // user journey:
      // - Install web app as browser shortcut on post-M122 CrOS device.
      // - Sync installation to pre-M122 CrOS device.
      // - Check that it is synced as a browser shortcut.
      // TODO(crbug.com/321617981): Remove when there are sufficiently few
      // pre-M122 CrOS devices in circulation.
      web_app.UpdateDefaultUserDisplayModeInSyncProto(
          sync_pb::WebAppSpecifics_UserDisplayMode_BROWSER);
      break;

    case sync_pb::WebAppSpecifics_UserDisplayMode_STANDALONE: {
      // Ensure standalone averse apps don't get defaulted to kStandalone on
      // non-CrOS devices via sync.
      // Example user journey:
      // - Install Google Docs as a standalone web app.
      // - Sync installation to non-CrOS device.
      // - Check that it is synced as a browser shortcut.
      // TODO(crbug.com/321617972): Remove when Windows/Mac/Linux support for
      // tabbed web apps is in sufficient circulation.
      bool is_standalone_averse_app =
          web_app.app_id() == ash::kGoogleDocsAppId ||
          web_app.app_id() == ash::kGoogleSheetsAppId ||
          web_app.app_id() == ash::kGoogleSlidesAppId;
      if (!is_standalone_averse_app) {
        break;
      }
      web_app.UpdateDefaultUserDisplayModeInSyncProto(
          sync_pb::WebAppSpecifics_UserDisplayMode_BROWSER);
      break;
    }

    case sync_pb::WebAppSpecifics_UserDisplayMode_TABBED:
      // This can only be reached when kDesktopPWAsTabStripSettings is enabled,
      // this is only for testing and is planned to be removed.
      return;
    case sync_pb::WebAppSpecifics_UserDisplayMode_UNSPECIFIED:
      // Ignore unknown UserDisplayMode values.
      return;
  }
}
#endif  // BUILDFLAG(IS_CHROMEOS)

FinalizeInstallOrUpdateJob::FinalizeInstallOrUpdateJob(
    Profile& profile,
    Lock* lock,
    WithAppResources* lock_resources,
    const WebAppInstallInfo& web_app_info,
    const FinalizeJobOptions& options,
    std::unique_ptr<FinalizerDelegate> finalizer_delegate)
    : profile_(profile),
      provider_(WebAppProvider::GetForWebApps(&profile_.get())),
      clock_(&provider_->clock()),
      lock_(lock),
      resources_lock_(lock_resources),
      web_app_info_(web_app_info.Clone()),
      app_id_(GenerateAppIdFromManifestId(web_app_info_.manifest_id())),
      options_(options),
      finalizer_delegate_(std::move(finalizer_delegate)) {
  // Silent updates should always overwrite existing manifest fields.
  if (options_.is_silent_update) {
    CHECK(options_.overwrite_existing_manifest_fields);
  }
}

FinalizeInstallOrUpdateJob::~FinalizeInstallOrUpdateJob() = default;

void FinalizeInstallOrUpdateJob::Start(InstallFinalizedCallback callback) {
  if (options_.install_state == proto::InstallState::SUGGESTED_FROM_MIGRATION &&
      web_app_info_.migration_sources.empty()) {
    std::move(callback).Run(
        webapps::AppId(), webapps::InstallResultCode::kNoValidMigrationSource);
    return;
  }
  callback_ = std::move(callback);

#if BUILDFLAG(IS_LINUX)
  if (ShouldRunPortalPreflight(options_)) {
    gfx::ImageFamily image_family;
    const IconBitmaps& icons = web_app_info_.trusted_icon_bitmaps.any.empty()
                                   ? web_app_info_.icon_bitmaps
                                   : web_app_info_.trusted_icon_bitmaps;
    for (const auto& [size, bitmap] : icons.any) {
      if (!bitmap.drawsNothing()) {
        image_family.Add(gfx::ImageSkia::CreateFrom1xBitmap(bitmap));
      }
    }
    PreparePortalInstallOnUIThread(
        base::UTF16ToUTF8(web_app_info_.title.value()),
        GetShortcutIconBytes(image_family), web_app_info_.start_url(),
        base::BindOnce(&FinalizeInstallOrUpdateJob::OnPortalPreflightCompleted,
                       weak_ptr_factory_.GetWeakPtr()));
    return;
  }
#endif  // BUILDFLAG(IS_LINUX)

  ContinueStartAfterPreflight();
}

#if BUILDFLAG(IS_LINUX)
// static
bool FinalizeInstallOrUpdateJob::ShouldRunPortalPreflight(
    const FinalizeJobOptions& options) {
  return !options.is_silent_update &&
         options.install_state ==
             proto::InstallState::INSTALLED_WITH_OS_INTEGRATION &&
         options.source == WebAppManagement::kUserInstalled &&
         ShouldUseDynamicLauncherPortal();
}

void FinalizeInstallOrUpdateJob::OnPortalPreflightCompleted(
    base::expected<std::string, PrepareInstallError> result) {
  if (result.has_value()) {
    portal_token_ = std::move(*result);
    ContinueStartAfterPreflight();
    return;
  }
  switch (result.error()) {
    case PrepareInstallError::kUserCancelled:
      RunCallbackAndResetLock(webapps::AppId(),
                              webapps::InstallResultCode::kUserInstallDeclined);
      return;
    case PrepareInstallError::kUnavailable:
    case PrepareInstallError::kFailed:
      ContinueStartAfterPreflight();
      return;
  }
}
#endif  // BUILDFLAG(IS_LINUX)

void FinalizeInstallOrUpdateJob::ContinueStartAfterPreflight() {
  webapps::ManifestId manifest_id = web_app_info_.manifest_id();

  if (options_.is_silent_update) {
    const WebApp* existing_web_app = registrar().GetAppById(app_id_);
    if (!existing_web_app ||
        existing_web_app->is_from_sync_and_pending_installation()) {
      CHECK_EQ(app_id_, existing_web_app->app_id());
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&FinalizeInstallOrUpdateJob::RunCallbackAndResetLock,
                         weak_ptr_factory_.GetWeakPtr(), webapps::AppId(),
                         webapps::InstallResultCode::kWebAppDisabled));
      return;
    }

    if (SubAppScopeOverlapWithParentOrSibling(existing_web_app)) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(
              &FinalizeInstallOrUpdateJob::RunCallbackAndResetLock,
              weak_ptr_factory_.GetWeakPtr(), webapps::AppId(),
              webapps::InstallResultCode::kNotValidManifestForWebApp));
      return;
    }

    options_.install_state = existing_web_app->install_state();
  }

  bool needs_scope_validation =
      !web_app_info_.scope_extensions.empty() &&
      !web_app_info_.validated_scope_extensions.has_value();
  bool needs_migration_validation =
      !web_app_info_.migration_sources.empty();

  if (options_.skip_origin_association_validation ||
      (!needs_scope_validation && !needs_migration_validation)) {
    OnOriginAssociationValidated(OriginAssociations());
    return;
  }
  OriginAssociations origin_associations;
  if (needs_scope_validation) {
    origin_associations.scope_extensions = web_app_info_.scope_extensions;
  }
  if (needs_migration_validation) {
    origin_associations.migration_sources = web_app_info_.migration_sources;
  }
  origin_association_manager().GetWebAppOriginAssociations(
      manifest_id.value(), std::move(origin_associations),
      base::BindOnce(&FinalizeInstallOrUpdateJob::OnOriginAssociationValidated,
                     weak_ptr_factory_.GetWeakPtr()));
}

void FinalizeInstallOrUpdateJob::OnOriginAssociationValidated(
    OriginAssociations validated_origin_associations) {
  const WebApp* existing_web_app = registrar().GetAppById(app_id_);

  if (options_.is_silent_update) {
    if (!existing_web_app ||
        existing_web_app->is_from_sync_and_pending_installation()) {
      CHECK_EQ(app_id_, existing_web_app->app_id());
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&FinalizeInstallOrUpdateJob::RunCallbackAndResetLock,
                         weak_ptr_factory_.GetWeakPtr(), webapps::AppId(),
                         webapps::InstallResultCode::kWebAppDisabled));
      return;
    }
  }

  std::unique_ptr<WebApp> web_app;
  if (existing_web_app) {
    web_app = std::make_unique<WebApp>(*existing_web_app);
  } else {
    CHECK(!options_.is_silent_update);
    // TODO(crbug.com/344718166): Ensure that manifest_id corresponds to app_id
    // here.
    web_app = std::make_unique<WebApp>(
        web_app_info_.manifest_id(), web_app_info_.start_url(),
        web_app_info_.scope, web_app_info_.parent_app_id);
    web_app->SetInstallState(proto::SUGGESTED_FROM_ANOTHER_DEVICE);
  }

  ScopeExtensions validated_scope_extensions =
      web_app_info_.validated_scope_extensions.value_or(
          validated_origin_associations.scope_extensions);
  for (auto& scope_extension : validated_scope_extensions) {
    // This is done to prune any queries or fragments from the scope URL which
    // may have been skipped by WebAppOriginAssociationManager validation.
    scope_extension = ScopeExtensionInfo::CreateForScope(
        scope_extension.scope, scope_extension.has_origin_wildcard);
  }
  web_app->SetValidatedScopeExtensions(validated_scope_extensions);
  web_app->SetValidatedMigrationSources(
      validated_origin_associations.migration_sources);

  // When testing, the database state is compared with the in-memory registry,
  // and because proto time has less granularity, this comparison fails unless
  // we pre-downgrade to proto time and back before saving in our database.
  const base::Time now_time =
      syncer::ProtoTimeToTime(syncer::TimeToProtoTime(clock_->Now()));

  // Handle going from SUGGESTED_FROM_MIGRATION to any other state. This
  // ensures that the apps under migration can have their state overridden by
  // flows that are allowed to do so, like a sync install.
  // In such cases we do want to overwrite as much state as possible, even if
  // that wasn't initially specified in `options_`.
  if (web_app->install_state() ==
          proto::InstallState::SUGGESTED_FROM_MIGRATION &&
      options_.install_state != proto::InstallState::SUGGESTED_FROM_MIGRATION) {
    web_app->SetInstallState(options_.install_state);
    options_.overwrite_existing_manifest_fields = true;
    if (web_app_info_.user_display_mode.has_value()) {
      web_app->SetUserDisplayMode(*web_app_info_.user_display_mode);
    }
  }
  web_app->SetOriginAssociationLastValidationCheckTime(now_time);

  if (finalizer_delegate_) {
    finalizer_delegate_->ConfigureCustomFields(web_app.get(), web_app_info_);
  }

  if (options_.is_silent_update) {
    // This timestamps the applied manifest even if saving a pending icon
    // change later fails.
    web_app->SetManifestUpdateTime(now_time);
  } else {
    SetWebAppFieldsForInstall(web_app.get(), existing_web_app, now_time);
  }

  if (options_.install_state !=
          proto::InstallState::INSTALLED_WITH_OS_INTEGRATION &&
      !options_.is_silent_update) {
    DCHECK(!(options_.add_to_applications_menu || options_.add_to_desktop ||
             options_.add_to_quick_launch_bar))
        << "Cannot create os hooks for a non-fully installed app";
  }

  std::optional<WebAppScope> old_scope;
  if (existing_web_app) {
    old_scope = existing_web_app->GetScope();
  }

  CommitCallback commit_callback =
      base::BindOnce(&FinalizeInstallOrUpdateJob::OnDatabaseCommitCompleted,
                     weak_ptr_factory_.GetWeakPtr(), std::move(old_scope));

  // Ensure that the pending update info is always reset whenever Finalize*() is
  // called, to ensure that the state of icons on disk or new installs do not
  // have left over pending updates. This should not be reset during silent
  // updates, as ManifestUpdateJob manages pending_update_info itself after
  // finalize finishes.
  if (options_.overwrite_existing_manifest_fields &&
      !options_.is_silent_update) {
    web_app->SetPendingUpdateInfo(std::nullopt);
  }

  // Filter out shortcuts that are not in the scope or extended scope.
  // Note: This must be called after the scope and validated scope extensions
  // are set.
  std::vector<WebAppShortcutsMenuItemInfo> valid_shortcuts;
  std::vector<IconBitmaps> valid_shortcut_icon_bitmaps;
  WebAppScope effective_scope = web_app->GetScope();
  for (size_t i = 0; i < web_app_info_.shortcuts_menu_item_infos.size(); ++i) {
    const auto& shortcut = web_app_info_.shortcuts_menu_item_infos[i];
    if (effective_scope.IsInScope(shortcut.url)) {
      valid_shortcuts.push_back(shortcut);
      if (i < web_app_info_.shortcuts_menu_icon_bitmaps.size()) {
        valid_shortcut_icon_bitmaps.push_back(
            std::move(web_app_info_.shortcuts_menu_icon_bitmaps[i]));
      }
    }
  }
  web_app_info_.shortcuts_menu_item_infos = std::move(valid_shortcuts);
  web_app_info_.shortcuts_menu_icon_bitmaps =
      std::move(valid_shortcut_icon_bitmaps);
  CHECK_EQ(web_app_info_.shortcuts_menu_item_infos.size(),
           web_app_info_.shortcuts_menu_icon_bitmaps.size());

  if (options_.overwrite_existing_manifest_fields ||
      options_.is_silent_update || !existing_web_app) {
    SetWebAppManifestFieldsAndWriteData(std::move(web_app),
                                        std::move(commit_callback));
  } else {
    // Updates the web app with an additional source.
    CommitToSyncBridge(std::move(web_app), std::move(commit_callback),
                       /*success=*/true);
  }
}

void FinalizeInstallOrUpdateJob::SetWebAppFieldsForInstall(
    WebApp* web_app,
    const WebApp* existing_web_app,
    const base::Time now_time) {
  CHECK(!options_.is_silent_update);

  // The UI may initiate a full install to overwrite the existing
  // non-locally-installed app. Therefore, `install_state` can be
  // promoted to `INSTALLED_WITH_OS_INTEGRATION`, but not vice versa.
  if (options_.install_state ==
      proto::InstallState::INSTALLED_WITH_OS_INTEGRATION) {
    web_app->SetInstallState(
        proto::InstallState::INSTALLED_WITH_OS_INTEGRATION);
    // The last install time is always updated if the app has been locally
    // installed, but the first install time is updated only once.
    if (web_app->first_install_time().is_null()) {
      web_app->SetFirstInstallTime(now_time);
    }
    // The last install time is updated whenever we (re)install/update.
    web_app->SetLatestInstallTime(now_time);
  }

  // Handle going from SUGGESTED_FROM_ANOTHER_DEVICE ->
  // INSTALLED_WITHOUT_OS_INTEGRATION
  if (web_app->install_state() ==
          proto::InstallState::SUGGESTED_FROM_ANOTHER_DEVICE &&
      options_.install_state ==
          proto::InstallState::INSTALLED_WITHOUT_OS_INTEGRATION) {
    web_app->SetInstallState(
        proto::InstallState::INSTALLED_WITHOUT_OS_INTEGRATION);
  }

  // If the app install state is explicitly set to be suggested from migration,
  // honor that over any existing values.
  if (options_.install_state == proto::InstallState::SUGGESTED_FROM_MIGRATION) {
    web_app->SetInstallState(proto::InstallState::SUGGESTED_FROM_MIGRATION);
    if (web_app->first_install_time().is_null()) {
      web_app->SetFirstInstallTime(now_time);
    }
    web_app->SetLatestInstallTime(now_time);
  }

  // Set |user_display_mode| and any user-controllable fields here if this
  // install is user initiated or it's a new app.
  if (ShouldInstallOverwriteUserDisplayMode(options_.install_surface) ||
      !existing_web_app) {
    CHECK(web_app_info_.user_display_mode.has_value(),
          base::NotFatalUntil::M162);
    web_app->SetUserDisplayMode(*web_app_info_.user_display_mode);
  }
  if (options_.run_on_os_login_mode.has_value()) {
    web_app->SetRunOnOsLoginMode(options_.run_on_os_login_mode.value());
  }
#if BUILDFLAG(IS_CHROMEOS)
  ApplyUserDisplayModeSyncMitigations(options_, *web_app);
#endif  // BUILDFLAG(IS_CHROMEOS)
  CHECK(HasCurrentPlatformUserDisplayMode(web_app->sync_proto()));

#if BUILDFLAG(IS_MAC)
  // Only set this flag for newly installed DIY apps on Mac
  if (web_app->is_diy_app() &&
      (!existing_web_app || options_.overwrite_existing_manifest_fields)) {
    web_app->SetDiyAppIconsMaskedOnMac(true);
  }
#endif

  // `WebApp::chromeos_data` has a default value already. Only override if the
  // caller provided a new value.
  if (options_.chromeos_data.has_value()) {
    web_app->SetWebAppChromeOsData(options_.chromeos_data.value());
  }

  if (provider_->policy_manager().IsWebAppInDisabledList(app_id_) &&
      web_app->chromeos_data().has_value() &&
      !web_app->chromeos_data()->is_disabled) {
    std::optional<WebAppChromeOsData> cros_data = web_app->chromeos_data();
    cros_data->is_disabled = true;
    web_app->SetWebAppChromeOsData(std::move(cros_data));
  }

#if BUILDFLAG(IS_CHROMEOS)
  // `WebApp::system_web_app_data` has a default value already. Only override if
  // the caller provided a new value.
  if (options_.system_web_app_data.has_value()) {
    web_app->client_data()->system_web_app_data =
        options_.system_web_app_data.value();
  }
#endif

  web_app->SetParentAppId(web_app_info_.parent_app_id);
  web_app->SetAdditionalSearchTerms(web_app_info_.additional_search_terms);

  bool is_app_suggested_for_migration =
      web_app->install_state() == proto::SUGGESTED_FROM_MIGRATION;
  if (is_app_suggested_for_migration) {
    CHECK_NE(options_.source, WebAppManagement::kSync)
        << " sync installs are not allowed for apps suggested from migration";
  }
  web_app->AddSource(options_.source);
  if (options_.source == WebAppManagement::kUserInstalled &&
      IsSyncEnabledForApps(&profile_.get()) &&
      !is_app_suggested_for_migration) {
    web_app->AddSource(WebAppManagement::kSync);
  }

  web_app->SetIsFromSyncAndPendingInstallation(false);
  web_app->SetLatestInstallSource(options_.install_surface);

  if (!web_app->generated_icon_fix().has_value()) {
    web_app->SetGeneratedIconFix(web_app_info_.generated_icon_fix);
  }

  if (web_app_info_.installed_by.has_value()) {
    web_app->AddInstalledByInfo(
        AppInstalledBy(clock_->Now(), web_app_info_.installed_by.value()));
  }

  WriteManagementData(*web_app, options_.source, web_app_info_.is_placeholder,
                      web_app_info_.install_url,
                      web_app_info_.additional_policy_ids);
}

void FinalizeInstallOrUpdateJob::SetWebAppManifestFieldsAndWriteData(
    std::unique_ptr<WebApp> web_app,
    CommitCallback commit_callback) {
  const WebApp* existing_app = registrar().GetAppById(web_app->app_id());

  SetWebAppManifestFields(web_app_info_, *web_app,
                          options_.skip_icon_writes_on_download_failure);
  AdjustAppStateBeforeCommit(existing_app, *web_app, *provider_);

  auto write_translations_callback = base::BindOnce(
      &FinalizeInstallOrUpdateJob::WriteTranslations,
      weak_ptr_factory_.GetWeakPtr(), web_app_info_.translations);
  auto commit_to_sync_bridge_callback =
      base::BindOnce(&FinalizeInstallOrUpdateJob::CommitToSyncBridge,
                     weak_ptr_factory_.GetWeakPtr(), std::move(web_app));
  auto on_icon_write_complete_callback =
      base::BindOnce(std::move(write_translations_callback),
                     base::BindOnce(std::move(commit_to_sync_bridge_callback),
                                    std::move(commit_callback)));

  // Do not overwrite the icon data in the DB if icon downloading has failed. We
  // skip directly to writing translations and then writing the app via the
  // WebAppSyncBridge.
  if (options_.skip_icon_writes_on_download_failure) {
    std::move(on_icon_write_complete_callback).Run(/*success=*/true);
  } else {
    IconBitmaps icon_bitmaps = web_app_info_.icon_bitmaps;
    ShortcutsMenuIconBitmaps shortcuts_menu_icon_bitmaps =
        web_app_info_.shortcuts_menu_icon_bitmaps;
    IconsMap other_icon_bitmaps = web_app_info_.other_icon_bitmaps;
    IconBitmaps trusted_icon_bitmaps = web_app_info_.trusted_icon_bitmaps;

    icon_manager().WriteData(
        app_id_, std::move(icon_bitmaps), std::move(trusted_icon_bitmaps),
        std::move(shortcuts_menu_icon_bitmaps), std::move(other_icon_bitmaps),
        std::move(on_icon_write_complete_callback));
  }
}

void FinalizeInstallOrUpdateJob::WriteTranslations(
    const base::flat_map<std::string, blink::Manifest::TranslationItem>&
        translations,
    CommitCallback commit_callback,
    bool success) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (!success) {
    std::move(commit_callback).Run(success);
    return;
  }
  translation_manager().WriteTranslations(app_id_, translations,
                                          std::move(commit_callback));
}
void FinalizeInstallOrUpdateJob::CommitToSyncBridge(
    std::unique_ptr<WebApp> web_app,
    CommitCallback commit_callback,
    bool success) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (!success) {
    std::move(commit_callback).Run(success);
    return;
  }

  ScopedRegistryUpdate update =
      sync_bridge().BeginUpdate(std::move(commit_callback));

  WebApp* app_to_override = update->UpdateApp(app_id_);
  if (app_to_override) {
    *app_to_override = std::move(*web_app);
  } else {
    update->CreateApp(std::move(web_app));
  }
}

// static
void FinalizeInstallOrUpdateJob::WriteManagementData(
    WebApp& web_app,
    WebAppManagement::Type source,
    bool is_placeholder,
    GURL install_url,
    std::vector<std::string> additional_policy_ids) {
  CHECK(web_app.management_data().HasSource(source)) << base::ToString(source);
  CHECK(!is_placeholder || kSourcesWithPlaceholder.Has(source))
      << base::ToString(source);
  CHECK(additional_policy_ids.empty() ||
        kSourcesWithAdditionalPolicyIds.Has(source))
      << base::ToString(source);
  if (kSourcesWithPlaceholder.Has(source)) {
    web_app.SetIsPlaceholder(source, is_placeholder);
  }
  if (kSourcesWithInstallUrls.Has(source) && install_url.is_valid()) {
    web_app.AddInstallUrl(source, std::move(install_url));
  }
  for (auto& policy_id : additional_policy_ids) {
    web_app.AddAdditionalPolicyId(std::move(policy_id));
  }
}

void FinalizeInstallOrUpdateJob::AdjustAppStateBeforeCommit(
    const WebApp* existing_app,
    WebApp& web_app,
    WebAppProvider& provider) {
  const auto& registrar = provider.registrar_unsafe();
  if (auto approval_state =
          AdjustFileHandlerUserApproval(registrar, existing_app, web_app)) {
    web_app.SetFileHandlerApprovalState(*approval_state);
  }

  // Schedule a command to update the pending migration info field for web apps
  // regardless of if the validated migration sources of the newly installed app
  // changed. If we already have a app installed that wants to be a migration
  // target for the newly installed app, this makes sure that this is reflected
  // correctly.
  provider.scheduler().ScheduleResolveWebAppPendingMigrationInfo(
      base::DoNothing());
}

void FinalizeInstallOrUpdateJob::OnDatabaseCommitCompleted(
    std::optional<WebAppScope> old_scope,
    bool success) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (!success) {
    RunCallbackAndResetLock(webapps::AppId(),
                            webapps::InstallResultCode::kWriteDataFailed);
    return;
  }

  const WebApp* web_app = registrar().GetAppById(app_id_);
  // TODO(dmurph): Verify this check is not needed and remove after
  // isolation work is done. https://crbug.com/40215411
  if (!web_app) {
    RunCallbackAndResetLock(
        webapps::AppId(),
        webapps::InstallResultCode::kAppNotInRegistrarAfterCommit);
    return;
  }
  if (old_scope.has_value() && old_scope.value() != web_app->GetScope()) {
    registrar().NotifyWebAppEffectiveScopeChanged(app_id_);
  }

  std::optional<SynchronizeOsOptions> synchronize_options;
  if (!options_.is_silent_update) {
    install_manager().NotifyWebAppInstalled(app_id_);

    synchronize_options.emplace();
    synchronize_options->add_shortcut_to_desktop = options_.add_to_desktop;
    synchronize_options->add_to_quick_launch_bar =
        options_.add_to_quick_launch_bar;
#if BUILDFLAG(IS_LINUX)
    synchronize_options->portal_token = portal_token_;
#endif  // BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_MAC)
    // The install dialog's Success step provides an explicit "Show in Finder"
    // button on macOS, so do not automatically reveal the app shim in Finder
    // during install finalization. Explicit post-install shortcut creation
    // (e.g. from chrome://apps) still passes `SHORTCUT_CREATION_BY_USER`.
    synchronize_options->reason = SHORTCUT_CREATION_AUTOMATED;
#else
    switch (options_.source) {
      case WebAppManagement::kSystem:
      case WebAppManagement::kPolicy:
      case WebAppManagement::kIwaPolicy:
      case WebAppManagement::kDefault:
      case WebAppManagement::kOem:
      case WebAppManagement::kApsDefault:
      case WebAppManagement::kIwaShimlessRma:
        synchronize_options->reason = SHORTCUT_CREATION_AUTOMATED;
        break;
      case WebAppManagement::kKiosk:
      case WebAppManagement::kSubApp:
      case WebAppManagement::kWebAppStore:
      case WebAppManagement::kOneDriveIntegration:
      case WebAppManagement::kSync:
      case WebAppManagement::kUserInstalled:
      case WebAppManagement::kIwaUserInstalled:
        synchronize_options->reason = SHORTCUT_CREATION_BY_USER;
        break;
    }
#endif  // BUILDFLAG(IS_MAC)
  }

  // OS integration should always be enabled on ChromeOS for manifest updates.
  bool should_skip_os_integration_on_manifest_update = false;
#if !BUILDFLAG(IS_CHROMEOS)
  // If the app being updated was installed by default and not also manually
  // installed by the user or an enterprise policy, disable os integration.
  should_skip_os_integration_on_manifest_update =
      options_.is_silent_update &&
      registrar().GetInstallState(app_id_) ==
          proto::InstallState::INSTALLED_WITHOUT_OS_INTEGRATION;
#endif  // !BUILDFLAG(IS_CHROMEOS)

  if (should_skip_os_integration_on_manifest_update) {
    OnHooksFinished();
    return;
  }

  os_integration_manager().Synchronize(
      app_id_,
      base::BindOnce(&FinalizeInstallOrUpdateJob::OnHooksFinished,
                     weak_ptr_factory_.GetWeakPtr()),
      synchronize_options);
}

void FinalizeInstallOrUpdateJob::OnHooksFinished() {
  // On ChromeOS, add the app to the shelf if requested during installation
  // (Quick Launch Bar addition).
  if (options_.add_to_quick_launch_bar &&
      provider_->ui_manager().CanAddAppToQuickLaunchBar()) {
    provider_->ui_manager().AddAppToQuickLaunchBar(app_id_);
  }

  // Only notify that os hooks were added if the installation was a 'full'
  // installation.
  if (registrar().GetInstallState(app_id_) ==
          proto::InstallState::INSTALLED_WITH_OS_INTEGRATION &&
      !options_.is_silent_update) {
    callback_ = std::move(callback_).Then(base::BindOnce(
        &FinalizeInstallOrUpdateJob::NotifyWebAppInstalledWithOsHooks,
        provider_, app_id_));
  }

  if (options_.is_silent_update) {
    install_manager().NotifyWebAppManifestUpdated(app_id_);
  }

  RunCallbackAndResetLock(
      app_id_, options_.is_silent_update
                   ? webapps::InstallResultCode::kSuccessAlreadyInstalled
                   : webapps::InstallResultCode::kSuccessNewInstall);
}

void FinalizeInstallOrUpdateJob::NotifyWebAppInstalledWithOsHooks(
    WebAppProvider* provider,
    webapps::AppId app_id) {
  provider->install_manager().NotifyWebAppInstalledWithOsHooks(app_id);
}

bool& FinalizeInstallOrUpdateJob::
    DisableUserDisplayModeSyncMitigationsForTesting() {
  static bool disable = false;
  return disable;
}

WebAppRegistrar& FinalizeInstallOrUpdateJob::registrar() const {
  if (resources_lock_) {
    return resources_lock_->registrar();
  }
  return provider_->registrar_unsafe();
}

WebAppSyncBridge& FinalizeInstallOrUpdateJob::sync_bridge() const {
  if (resources_lock_) {
    return resources_lock_->sync_bridge();
  }
  return provider_->sync_bridge_unsafe();
}

// TODO(crbug.com/259703817): This method is temporary, this should be removed
// once refactoring is complete and the job is solely dependent on the lock for
// these resources.
WebAppInstallManager& FinalizeInstallOrUpdateJob::install_manager() const {
  if (resources_lock_) {
    return resources_lock_->install_manager();
  }
  return provider_->install_manager();
}

// TODO(crbug.com/259703817): This method is temporary, this should be removed
// once refactoring is complete and the job is solely dependent on the lock for
// these resources.
WebAppIconManager& FinalizeInstallOrUpdateJob::icon_manager() const {
  if (resources_lock_) {
    return resources_lock_->icon_manager();
  }
  return provider_->icon_manager();
}

// TODO(crbug.com/259703817): This method is temporary, this should be removed
// once refactoring is complete and the job is solely dependent on the lock for
// these resources.
WebAppTranslationManager& FinalizeInstallOrUpdateJob::translation_manager()
    const {
  if (resources_lock_) {
    return resources_lock_->translation_manager();
  }
  return provider_->translation_manager();
}

// TODO(crbug.com/259703817): This method is temporary, this should be removed
// once refactoring is complete and the job is solely dependent on the lock for
// these resources.
OsIntegrationManager& FinalizeInstallOrUpdateJob::os_integration_manager()
    const {
  if (resources_lock_) {
    return resources_lock_->os_integration_manager();
  }
  return provider_->os_integration_manager();
}

// TODO(crbug.com/259703817): This method is temporary, this should be removed
// once refactoring is complete and the job is solely dependent on the lock for
// these resources.
WebAppOriginAssociationManager&
FinalizeInstallOrUpdateJob::origin_association_manager() const {
  if (lock_) {
    return lock_->origin_association_manager();
  }
  return provider_->origin_association_manager();
}

void FinalizeInstallOrUpdateJob::RunCallbackAndResetLock(
    webapps::AppId app_id,
    webapps::InstallResultCode code) {
  lock_ = nullptr;
  resources_lock_ = nullptr;
  std::move(callback_).Run(std::move(app_id), code);
}

}  // namespace web_app
