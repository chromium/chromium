// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/commands/external_app_resolution_command.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/extend.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/not_fatal_until.h"
#include "base/notreached.h"
#include "base/strings/to_string.h"
#include "base/values.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/web_applications/commands/web_app_command.h"
#include "chrome/browser/web_applications/commands/web_app_uninstall_command.h"
#include "chrome/browser/web_applications/custom_icon_fetcher.h"
#include "chrome/browser/web_applications/external_install_options.h"
#include "chrome/browser/web_applications/externally_managed_app_manager.h"
#include "chrome/browser/web_applications/jobs/finalize_install_or_update_job.h"
#include "chrome/browser/web_applications/jobs/install_from_info_job.h"
#include "chrome/browser/web_applications/jobs/install_placeholder_job.h"
#include "chrome/browser/web_applications/jobs/uninstall/remove_install_url_job.h"
#include "chrome/browser/web_applications/jobs/uninstall/web_app_uninstall_and_replace_job.h"
#include "chrome/browser/web_applications/locks/all_apps_lock.h"
#include "chrome/browser/web_applications/locks/shared_web_contents_with_app_lock.h"
#include "chrome/browser/web_applications/locks/web_app_lock_manager.h"
#include "chrome/browser/web_applications/proto/web_app.pb.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_filter.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_icon_operations.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_install_utils.h"
#include "chrome/browser/web_applications/web_app_management_type.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_ui_manager.h"
#include "chrome/browser/web_applications/web_contents/web_app_data_retriever.h"
#include "chrome/browser/web_applications/web_contents/web_contents_manager.h"
#include "components/services/app_service/public/cpp/app_launch_params.h"
#include "components/services/app_service/public/cpp/app_launch_util.h"
#include "components/webapps/browser/install_result_code.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "components/webapps/browser/uninstall_result_code.h"
#include "components/webapps/browser/web_contents/web_app_url_loader.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace web_app {

namespace {
// Returns a copy of `other` retaining only the fields that are needed for
// a shortcut (e.g icons), and using the document title and URL instead of
// manifest properties. This will strip out app-like fields (e.g. file
// handlers).
static WebAppInstallInfo CreateInstallInfoForCreateDiy(
    const GURL& document_url,
    const std::u16string& document_title,
    const WebAppInstallInfo& other) {
  WebAppInstallInfo create_diy_app_info(
      GenerateManifestIdFromStartUrlOnly(document_url), document_url);
  create_diy_app_info.title = document_title;
  create_diy_app_info.description = other.description;
  create_diy_app_info.manifest_url = other.manifest_url;
  create_diy_app_info.manifest_icons = other.manifest_icons;
  create_diy_app_info.icon_bitmaps = other.icon_bitmaps;
  create_diy_app_info.other_icon_bitmaps = other.other_icon_bitmaps;
  create_diy_app_info.is_generated_icon = other.is_generated_icon;
  create_diy_app_info.theme_color = other.theme_color;
  create_diy_app_info.dark_mode_theme_color = other.dark_mode_theme_color;
  create_diy_app_info.background_color = other.background_color;
  create_diy_app_info.dark_mode_background_color =
      other.dark_mode_background_color;
  create_diy_app_info.display_mode = other.display_mode;
  create_diy_app_info.display_override = other.display_override;
  create_diy_app_info.additional_search_terms = other.additional_search_terms;
  create_diy_app_info.install_url = other.install_url;
  create_diy_app_info.is_diy_app = true;

  return create_diy_app_info;
}

}  // namespace

ExternalAppResolutionCommand::ExternalAppResolutionCommand(
    Profile& profile,
    const ExternalInstallOptions& install_options,
    std::optional<webapps::AppId> installed_placeholder_app_id,
    InstalledCallback installed_callback)
    : WebAppCommand<SharedWebContentsLock,
                    ExternallyManagedAppManager::InstallResult>(
          "ExternalAppResolutionCommand",
          SharedWebContentsLockDescription(),
          std::move(installed_callback),
          /*args_for_shutdown=*/
          ExternallyManagedAppManager::InstallResult(
              webapps::InstallResultCode::
                  kCancelledOnWebAppProviderShuttingDown,
              std::nullopt,
              /*did_uninstall_and_replace=*/false)),
      profile_(profile),
      install_options_(install_options),
      installed_placeholder_app_id_(std::move(installed_placeholder_app_id)),
      install_surface_(ConvertExternalInstallSourceToInstallSource(
          install_options_.install_source)) {
  CHECK(!install_options_.install_placeholder ||
        kSourcesWithPlaceholder.Has(ConvertExternalInstallSourceToSource(
            install_options_.install_source)))
      << base::ToString(install_options_.install_source);
  GetMutableDebugValue().Set("external_install_options",
                             install_options_.AsDebugValue());
  GetMutableDebugValue().Set(
      "installed_placeholder_app_id",
      installed_placeholder_app_id_.has_value()
          ? base::ToString(installed_placeholder_app_id_.value())
          : "nullopt");
}

ExternalAppResolutionCommand::~ExternalAppResolutionCommand() = default;

void ExternalAppResolutionCommand::SetDataRetrieverForTesting(
    std::unique_ptr<WebAppDataRetriever> data_retriever) {
  data_retriever_ = std::move(data_retriever);
}

void ExternalAppResolutionCommand::SetOnLockUpgradedCallbackForTesting(
    base::OnceClosure callback) {
  on_lock_upgraded_callback_for_testing_ = std::move(callback);
}

void ExternalAppResolutionCommand::OnShutdown(
    base::PassKey<WebAppCommandManager>) const {
  webapps::InstallableMetrics::TrackInstallResult(false, install_surface_);
}

void ExternalAppResolutionCommand::StartWithLock(
    std::unique_ptr<SharedWebContentsLock> lock) {
  web_contents_lock_ = std::move(lock);
  web_contents_ = &web_contents_lock_->shared_web_contents();
  url_loader_ = web_contents_lock_->web_contents_manager().CreateUrlLoader();
  if (!data_retriever_) {
    data_retriever_ =
        web_contents_lock_->web_contents_manager().CreateDataRetriever();
  }
  CHECK(web_contents_ && !web_contents_->IsBeingDestroyed());

  if (install_options_.only_use_app_info_factory) {
    InstallFromInfo();
    return;
  }

  url_loader_->LoadUrl(
      install_options_.install_url, web_contents_.get(),
      webapps::WebAppUrlLoader::UrlComparison::kSameOrigin,
      base::BindOnce(
          &ExternalAppResolutionCommand::OnUrlLoadedAndBranchInstallation,
          weak_ptr_factory_.GetWeakPtr()));
}

WebAppProvider& ExternalAppResolutionCommand::provider() const {
  WebAppProvider* provider = WebAppProvider::GetForWebApps(&profile_.get());
  CHECK(provider);
  return *provider;
}

void ExternalAppResolutionCommand::Abort(webapps::InstallResultCode code) {
  GetMutableDebugValue().Set("abort_result_code", base::ToString(code));
  webapps::InstallableMetrics::TrackInstallResult(false, install_surface_);
  CompleteAndSelfDestruct(CommandResult::kFailure,
                          ExternallyManagedAppManager::InstallResult(
                              code, std::nullopt,
                              /*did_uninstall_and_replace=*/false));
}

void ExternalAppResolutionCommand::OnUrlLoadedAndBranchInstallation(
    webapps::WebAppUrlLoaderResult result) {
  // This is the main entry point for the command after the initial URL load.
  // From here, we branch into one of three paths:
  // 1. The URL loaded successfully, so we proceed with a regular web app
  //    installation.
  // 2. The URL failed to load, but we are configured to install a placeholder
  //    app as a fallback.
  // 3. The URL failed to load and we are not installing a placeholder, so we
  //    try to install from the app info factory as a last resort.
  GetMutableDebugValue().Set("load_url_result", base::ToString(result));
  if (result == webapps::WebAppUrlLoaderResult::kUrlLoaded) {
    if (IsCrossOriginCommittedDocument(*web_contents_,
                                       install_options_.install_url)) {
      RejectCrossOriginInstallInfo();
      return;
    }
    data_retriever_->GetWebAppInstallInfo(
        web_contents_.get(),
        base::BindOnce(
            &ExternalAppResolutionCommand::OnGetWebAppInstallInfoInCommand,
            weak_ptr_factory_.GetWeakPtr()));
    return;
  }

  // Avoid counting an error if we are shutting down. This matches later
  // stages of install where if the WebContents is destroyed we return early.
  if (result == webapps::WebAppUrlLoaderResult::kFailedWebContentsDestroyed &&
      !install_options_.install_placeholder) {
    Abort(webapps::InstallResultCode::kWebContentsDestroyed);
    return;
  }

  webapps::InstallResultCode code =
      webapps::InstallResultCode::kInstallURLLoadFailed;

  switch (result) {
    case webapps::WebAppUrlLoaderResult::kUrlLoaded:
      // Handled above.
      NOTREACHED();
    case webapps::WebAppUrlLoaderResult::kFailedWebContentsDestroyed:
      code = webapps::InstallResultCode::kWebContentsDestroyed;
      break;
    case webapps::WebAppUrlLoaderResult::kRedirectedUrlLoaded:
      code = webapps::InstallResultCode::kInstallURLRedirected;
      break;
    case webapps::WebAppUrlLoaderResult::kFailedUnknownReason:
      code = webapps::InstallResultCode::kInstallURLLoadFailed;
      break;
    case webapps::WebAppUrlLoaderResult::kFailedPageTookTooLong:
      code = webapps::InstallResultCode::kInstallURLLoadTimeOut;
      break;
    case webapps::WebAppUrlLoaderResult::kFailedErrorPageLoaded:
      code = webapps::InstallResultCode::kInstallURLLoadFailed;
      break;
  }

  MaybeInstallPlaceholderOrFallback(code);
}

void ExternalAppResolutionCommand::MaybeInstallPlaceholderOrFallback(
    webapps::InstallResultCode code) {
  // If we could not load the URL (or the resolved install info was rejected)
  // and we are supposed to install a placeholder as fallback, acquire with the
  // app id derived from the install url and lock this app id to see if this
  // placeholder is already installed.
  if (install_options_.install_placeholder) {
    if (installed_placeholder_app_id_.has_value() &&
        !install_options_.force_reinstall) {
      // No need to install a placeholder app again.
      GetMutableDebugValue().Set("success", true);
      CompleteAndSelfDestruct(
          CommandResult::kSuccess,
          PrepareResult(
              /*is_offline_install=*/false,
              ExternallyManagedAppManager::InstallResult(
                  webapps::InstallResultCode::kSuccessAlreadyInstalled,
                  *installed_placeholder_app_id_)));
      return;
    }

    CHECK(!apps_lock_);
    apps_lock_ = std::make_unique<SharedWebContentsWithAppLock>();
    command_manager()->lock_manager().UpgradeAndAcquireLock(
        std::move(web_contents_lock_), *apps_lock_,
        {GenerateAppId(/*manifest_id_path=*/std::nullopt,
                       install_options_.install_url)},
        base::BindOnce(
            &ExternalAppResolutionCommand::OnPlaceHolderAppLockAcquired,
            weak_ptr_factory_.GetWeakPtr()));
    return;
  }

  TryAppInfoFactoryOnFailure(ExternallyManagedAppManager::InstallResult(code));
}

void ExternalAppResolutionCommand::RejectCrossOriginInstallInfo() {
  GetMutableDebugValue().Set("cross_origin_install_info_rejected", true);
  web_app_info_.reset();
  MaybeInstallPlaceholderOrFallback(
      webapps::InstallResultCode::kInstallURLInvalid);
}

void ExternalAppResolutionCommand::OnGetWebAppInstallInfoInCommand(
    std::unique_ptr<WebAppInstallInfo> web_app_info) {
  // This is the first step of the main installation path. It is called after
  // the initial URL has loaded and basic information about the page has been
  // retrieved.
  install_params_ = ConvertExternalInstallOptionsToParams(install_options_);
  CHECK(install_params_.has_value());
  CHECK(web_contents_ && !web_contents_->IsBeingDestroyed());

  web_app_info_ = std::move(web_app_info);
  if (!web_app_info_) {
    // TODO(b/297340562): Fallback to install from info.
    Abort(webapps::InstallResultCode::kGetWebAppInstallInfoFailed);
    return;
  }

  // Write values from install_params_ to web_app_info.
  // Set start_url to fallback_start_url as web_contents may have been
  // redirected. Will be overridden by manifest values if present.
  const GURL& start_url = install_params_->fallback_start_url;
  CHECK(start_url.is_valid());
  web_app_info_->SetManifestIdAndStartUrl(
      GenerateManifestIdFromStartUrlOnly(start_url), start_url);

  if (install_params_->fallback_app_name.has_value()) {
    web_app_info_->title = install_params_->fallback_app_name.value();
  }

  data_retriever_->CheckInstallabilityAndRetrieveManifest(
      web_contents_.get(),
      base::BindOnce(
          &ExternalAppResolutionCommand::OnDidPerformInstallableCheck,
          weak_ptr_factory_.GetWeakPtr()));
}

void ExternalAppResolutionCommand::OnDidPerformInstallableCheck(
    std::optional<blink::Manifest> opt_manifest,
    bool valid_manifest_for_web_app,
    webapps::InstallableStatusCode error_code) {
  CHECK(install_params_.has_value());
  CHECK(web_contents_ && !web_contents_->IsBeingDestroyed());
  CHECK(web_app_info_);

  GetMutableDebugValue().Set("installable_error_code",
                             static_cast<int>(error_code));

  if (install_params_->require_manifest && !valid_manifest_for_web_app) {
    LOG(WARNING) << "Did not install " << web_app_info_->manifest_id().spec()
                 << " because it didn't have a manifest for web app";
    Abort(webapps::InstallResultCode::kNotValidManifestForWebApp);
    return;
  }

  // A system app should always have a manifest icon.
  if (install_surface_ == webapps::WebappInstallSource::SYSTEM_DEFAULT) {
    CHECK(opt_manifest);
    CHECK(!opt_manifest->icons().empty());
  }

  GetMutableDebugValue().Set("had_manifest", opt_manifest ? true : false);
  if (IsCrossOriginCommittedDocument(*web_contents_,
                                     install_options_.install_url) ||
      (opt_manifest && !url::IsSameOriginWith(install_options_.install_url,
                                              opt_manifest->id()))) {
    RejectCrossOriginInstallInfo();
    return;
  }

  if (install_params_->install_as_diy) {
    *web_app_info_ = CreateInstallInfoForCreateDiy(
        web_contents_->GetLastCommittedURL(), web_contents_->GetTitle(),
        *web_app_info_);
  }

  // Follow the path with a valid `opt_manifest`.
  if (opt_manifest) {
    RetrieveWebAppInfoFromManifest(std::move(*opt_manifest));
    return;
  }

  // Follow the path to install using the existing `web_app_info_`, AKA, the
  // fallback option.
  IconUrlSizeSet icon_urls = GetValidIconUrlsToDownload(*web_app_info_);
  content::RenderFrameHost* main_frame = web_contents_->GetPrimaryMainFrame();
  const GURL kAboutBlankURL(url::kAboutBlankURL);
  if (!web_contents_->GetVisibleURL().EqualsIgnoringRef(kAboutBlankURL) ||
      !main_frame->GetLastCommittedURL().EqualsIgnoringRef(kAboutBlankURL) ||
      !main_frame->GetLastCommittedOrigin().opaque()) {
    // Navigate to about:blank. This ensures that no further
    // navigation/redirection is still running that could interrupt icon
    // fetching.
    url_loader_->LoadUrl(
        kAboutBlankURL, web_contents_.get(),
        webapps::WebAppUrlLoader::UrlComparison::kExact,
        base::BindOnce(&ExternalAppResolutionCommand::
                           OnPreparedForIconRetrievingForFallbackInfo,
                       weak_ptr_factory_.GetWeakPtr(), std::move(icon_urls)));
    return;
  }
  OnPreparedForIconRetrievingForFallbackInfo(
      std::move(icon_urls), webapps::WebAppUrlLoaderResult::kUrlLoaded);
}

void ExternalAppResolutionCommand::RetrieveWebAppInfoFromManifest(
    blink::Manifest manifest) {
  WebAppInstallInfoConstructOptions construct_options;
  construct_options.download_page_favicons = manifest.icons().empty();
  // For installations triggered via policy with `install_as_shortcut` set to
  // true, the app needs resources fetched from the manifest and it should also
  // behave like DIY apps.
  construct_options.force_override_name = install_params_->install_as_diy;

  // All external installs are done by Chrome and can be considered trusted.
  construct_options.use_manifest_icons_as_trusted = true;

  GetMutableDebugValue().Set("manifest_id", manifest.id().spec());

  manifest_to_install_info_job_ =
      ManifestToWebAppInstallInfoJob::CreateAndStart(
          manifest, *data_retriever_.get(),
          /*background_installation=*/true, install_surface_,
          web_contents_->GetWeakPtr(), [](IconUrlSizeSet&) {},
          GetMutableDebugValue(),
          base::BindOnce(&ExternalAppResolutionCommand::
                             OnWebAppInstallInfoParsedFromManifest,
                         weak_ptr_factory_.GetWeakPtr()),
          construct_options, web_app_info_->Clone());
}

void ExternalAppResolutionCommand::OnWebAppInstallInfoParsedFromManifest(
    std::unique_ptr<WebAppInstallInfo> install_info) {
  CHECK(install_params_.has_value());
  CHECK(web_contents_ && !web_contents_->IsBeingDestroyed());

  web_app_info_ = std::move(install_info);
  if (install_params_->install_as_diy) {
    web_app_info_->is_diy_app = true;
    const GURL document_url = web_contents_->GetLastCommittedURL();
    web_app_info_->SetManifestIdAndStartUrl(
        GenerateManifestIdFromStartUrlOnly(document_url), document_url);
  }
  UpdateInfoWithParamsAndUpgradeLock(web_app_info_->is_generated_icon);
}

void ExternalAppResolutionCommand::OnPreparedForIconRetrievingForFallbackInfo(
    IconUrlSizeSet icon_urls,
    webapps::WebAppUrlLoaderResult result) {
  GetMutableDebugValue().Set("fallback_about_blank_load_result",
                             base::ToString(result));
  if (result == webapps::WebAppUrlLoaderResult::kFailedWebContentsDestroyed ||
      !web_contents_ || web_contents_->IsBeingDestroyed()) {
    Abort(webapps::InstallResultCode::kWebContentsDestroyed);
    return;
  }

  content::RenderFrameHost* main_frame = web_contents_->GetPrimaryMainFrame();
  const GURL& committed_url = main_frame->GetLastCommittedURL();
  const url::Origin& committed_origin = main_frame->GetLastCommittedOrigin();
  const bool is_browser_about_blank =
      committed_url.EqualsIgnoringRef(GURL(url::kAboutBlankURL)) &&
      committed_origin.opaque();
  // Allowing `install_options_.install_url`'s origin matches the
  // manifest-install trust boundary and supports `FakeWebContentsManager` tests
  // that do not commit `about:blank`.
  const bool has_unexpected_committed_document =
      !is_browser_about_blank &&
      IsCrossOriginCommittedDocument(*web_contents_,
                                     install_options_.install_url);
  if (result != webapps::WebAppUrlLoaderResult::kUrlLoaded ||
      has_unexpected_committed_document) {
    GetMutableDebugValue().Set("fallback_committed_url",
                               committed_url.possibly_invalid_spec());
    OnIconsRetrievedUpgradeLockDescription(
        IconsDownloadedResult::kPrimaryPageChanged, IconsMap{},
        DownloadedIconsHttpResults{});
    return;
  }

  // `download_page_favicons` is false because `web_contents_` has been reset
  // to `about:blank` (or remains on `install_options_.install_url`'s origin in
  // tests) and only the icons in `icon_urls` are downloaded.
  data_retriever_->GetIcons(
      web_contents_.get(), std::move(icon_urls),
      /*download_page_favicons=*/false,
      /*fail_all_if_any_fail=*/false,
      base::BindOnce(
          &ExternalAppResolutionCommand::OnIconsRetrievedUpgradeLockDescription,
          weak_ptr_factory_.GetWeakPtr()));
}

void ExternalAppResolutionCommand::OnIconsRetrievedUpgradeLockDescription(
    IconsDownloadedResult result,
    IconsMap icons_map,
    DownloadedIconsHttpResults icons_http_results) {
  CHECK(install_params_.has_value());
  CHECK(web_contents_ && !web_contents_->IsBeingDestroyed());

  // External installs are considered trusted, all manifest icons can be used as
  // trusted ones.
  CHECK(webapps::InstallableMetrics::IsInstallSurfaceConsideredTrusted(
            install_surface_),
        base::NotFatalUntil::M155)
      << install_surface_;
  web_app_info_->trusted_icons = web_app_info_->manifest_icons;
  PopulateProductIcons(web_app_info_.get(), &icons_map);
  PopulateTrustedIconBitmaps(*web_app_info_.get(), icons_map);
  PopulateOtherIcons(web_app_info_.get(), icons_map);
  if (web_app_info_->is_generated_icon) {
    GetMutableDebugValue().Set("is_generated_icon", true);
  }

  RecordDownloadedIconsResultAndHttpStatusCodes(result, icons_http_results);

  base::DictValue icon_errors =
      LogDownloadedIconsErrors(result, icons_map, icons_http_results);
  if (!icon_errors.empty()) {
    GetMutableDebugValue().Set("icon_errors", std::move(icon_errors));
  }
  UpdateInfoWithParamsAndUpgradeLock(result !=
                                     IconsDownloadedResult::kCompleted);
}

void ExternalAppResolutionCommand::UpdateInfoWithParamsAndUpgradeLock(
    bool icon_download_failed) {
  if (install_options_.override_icon_url) {
    custom_icon_fetcher_ = std::make_unique<CustomIconFetcher>(
        &profile_.get(), install_options_.override_icon_url.value(),
        install_options_.override_icon_hash);
    custom_icon_fetcher_->StartRequest(base::BindOnce(
        &ExternalAppResolutionCommand::OnCustomIconDecodedPopulateBitmaps,
        weak_ptr_factory_.GetWeakPtr()));
    return;
  }

  ContinueUpdateInfoWithParamsAndUpgradeLock(icon_download_failed);
}

void ExternalAppResolutionCommand::OnCustomIconDecodedPopulateBitmaps(
    std::optional<SkBitmap> bitmap) {
  custom_icon_fetcher_.reset();
  bool icon_download_failed = true;

  // Populate the manifest and trusted icons from the downloaded custom icon
  // urls.
  if (bitmap) {
    CHECK(!bitmap->drawsNothing());
    web_app_info_->icon_bitmaps.any.clear();
    web_app_info_->icon_bitmaps.maskable.clear();
    web_app_info_->icon_bitmaps.monochrome.clear();
    web_app_info_->trusted_icon_bitmaps.any.clear();
    web_app_info_->trusted_icon_bitmaps.maskable.clear();
    web_app_info_->trusted_icon_bitmaps.monochrome.clear();

    IconsMap icons_map;
    icons_map.emplace(install_options_.override_icon_url.value(),
                      std::vector<SkBitmap>{bitmap.value()});
    PopulateProductIcons(web_app_info_.get(), &icons_map);

    apps::IconInfo trusted_bitmap;
    trusted_bitmap.url = install_options_.override_icon_url.value();
    web_app_info_->trusted_icons = {trusted_bitmap};
    PopulateTrustedIconBitmaps(*web_app_info_.get(), icons_map);
    icon_download_failed = false;
  }

  ContinueUpdateInfoWithParamsAndUpgradeLock(icon_download_failed);
}

void ExternalAppResolutionCommand::ContinueUpdateInfoWithParamsAndUpgradeLock(
    bool icon_download_failed) {
  if (!url::IsSameOriginWith(install_options_.install_url,
                             web_app_info_->manifest_id().value())) {
    RejectCrossOriginInstallInfo();
    return;
  }

  // TODO(b/300878868): Reject installation if the manifest id provided in the
  // WebAppInstallForceList does not match the final manifest id.
  app_id_ = GenerateAppIdFromManifestId(web_app_info_->manifest_id());
  CHECK(!app_id_.empty());
  GetMutableDebugValue().Set("app_id", app_id_);

  ApplyParamsToWebAppInstallInfo(*install_params_, *web_app_info_);
  // Upgrade to app_lock_
  apps_lock_ = std::make_unique<SharedWebContentsWithAppLock>();
  command_manager()->lock_manager().UpgradeAndAcquireLock(
      std::move(web_contents_lock_), *apps_lock_, {app_id_},
      base::BindOnce(
          &ExternalAppResolutionCommand::OnLockUpgradedFinalizeInstall,
          weak_ptr_factory_.GetWeakPtr(), icon_download_failed));
}

void ExternalAppResolutionCommand::OnLockUpgradedFinalizeInstall(
    bool icon_download_failed) {
  CHECK(apps_lock_->IsGranted());
  CHECK(install_params_.has_value() && !app_id_.empty());
  CHECK(web_contents_ && !web_contents_->IsBeingDestroyed());

  if (on_lock_upgraded_callback_for_testing_) {
    std::move(on_lock_upgraded_callback_for_testing_).Run();
  }

  FinalizeJobOptions finalize_options(install_surface_);
  finalize_options.overwrite_existing_manifest_fields =
      install_params_->force_reinstall;

  ApplyParamsToFinalizeOptions(*install_params_, finalize_options);

  if (install_params_->user_display_mode.has_value()) {
    web_app_info_->user_display_mode = install_params_->user_display_mode;
  }
  finalize_options.add_to_applications_menu =
      install_params_->add_to_applications_menu;
  finalize_options.add_to_desktop = install_params_->add_to_desktop;
  finalize_options.add_to_quick_launch_bar =
      install_params_->add_to_quick_launch_bar;
  // TODO(crbug.com/379136842): This is likely too 'permissive' of a check,
  // and different more restrictive filter should likely be used instead.
  if (apps_lock_->registrar().AppMatches(
          app_id_, WebAppFilter::IsAppSurfaceableToUser())) {
    // If an installation is triggered for the same app but with a
    // different install_url, then we overwrite the manifest fields.
    // If icon downloads fail, then we would not overwrite the icon
    // in the web_app DB.
    finalize_options.overwrite_existing_manifest_fields = true;
    finalize_options.skip_icon_writes_on_download_failure =
        icon_download_failed;
  }

  install_job_.emplace(*profile_, apps_lock_.get(), apps_lock_.get(),
                       *web_app_info_, finalize_options);

  install_job_->Start(
      base::BindOnce(&ExternalAppResolutionCommand::OnInstallFinalized,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ExternalAppResolutionCommand::OnInstallFinalized(
    const webapps::AppId& app_id,
    webapps::InstallResultCode code) {
  install_job_.reset();
  CHECK(web_contents_ && !web_contents_->IsBeingDestroyed());
  install_code_ = code;

  GetMutableDebugValue().Set("install_code", base::ToString(code));
  if (!webapps::IsSuccess(code)) {
    TryAppInfoFactoryOnFailure(
        ExternallyManagedAppManager::InstallResult(code));
    return;
  }

  CHECK_EQ(app_id, app_id_);
  RecordWebAppInstallationTimestamp(
      Profile::FromBrowserContext(web_contents_->GetBrowserContext())
          ->GetPrefs(),
      app_id_, install_surface_);

  webapps::InstallableMetrics::TrackInstallResult(webapps::IsSuccess(code),
                                                  install_surface_);

  CHECK(apps_lock_);

  uninstall_and_replace_job_.emplace(
      &profile_.get(),
      *GetMutableDebugValue().EnsureDict("uninstall_and_replace_job"),
      *apps_lock_, install_options_.uninstall_and_replace, app_id_,
      base::BindOnce(&ExternalAppResolutionCommand::
                         OnUninstallAndReplaceCompletedUninstallPlaceholder,
                     weak_ptr_factory_.GetWeakPtr()));
  uninstall_and_replace_job_->Start();
}

void ExternalAppResolutionCommand::
    OnUninstallAndReplaceCompletedUninstallPlaceholder(
        bool uninstall_triggered) {
  CHECK(apps_lock_);
  uninstalled_for_replace_ = uninstall_triggered;
  GetMutableDebugValue().Set("uninstalled_for_replace", uninstall_triggered);
  uninstall_and_replace_job_ = std::nullopt;

  const bool uninstall_placeholder =
      installed_placeholder_app_id_.has_value() &&
      *installed_placeholder_app_id_ != app_id_;
  GetMutableDebugValue().Set("uninstall_placeholder", uninstall_placeholder);

  if (!uninstall_placeholder) {
    CompleteAndSelfDestruct(
        CommandResult::kSuccess,
        PrepareResult(
            /*is_offline_install=*/false,
            ExternallyManagedAppManager::InstallResult(
                install_code_, app_id_, uninstalled_for_replace_)));
    return;
  }

  const bool is_placeholder_running =
      installed_placeholder_app_id_.has_value() &&
      (provider().ui_manager().GetNumWindowsForApp(
           *installed_placeholder_app_id_) > 0);
  GetMutableDebugValue().Set("is_placeholder_running", is_placeholder_running);

  if (is_placeholder_running) {
    provider().ui_manager().NotifyAppRelaunchState(
        *installed_placeholder_app_id_, app_id_, web_app_info_->title.value(),
        profile_->GetWeakPtr(), AppRelaunchState::kAppClosingForRelaunch);
  }

  relaunch_app_after_placeholder_uninstall_ =
      install_options_.placeholder_resolution_behavior ==
          PlaceholderResolutionBehavior::kCloseAndRelaunch &&
      is_placeholder_running;
  GetMutableDebugValue().Set("relaunch_app_after_placeholder_uninstall",
                             relaunch_app_after_placeholder_uninstall_);

  all_apps_lock_description_ = std::make_unique<AllAppsLockDescription>();
  all_apps_lock_ = std::make_unique<AllAppsLock>();
  command_manager()->lock_manager().UpgradeAndAcquireLock(
      std::move(apps_lock_), *all_apps_lock_,
      base::BindOnce(
          &ExternalAppResolutionCommand::OnAllAppsLockGrantedRemovePlaceholder,
          weak_ptr_factory_.GetWeakPtr()),
      FROM_HERE);
  web_contents_ = nullptr;
}

void ExternalAppResolutionCommand::OnAllAppsLockGrantedRemovePlaceholder() {
  CHECK(all_apps_lock_->IsGranted());
  CHECK(installed_placeholder_app_id_);

  remove_placeholder_job_.emplace(
      webapps::WebappUninstallSource::kPlaceholderReplacement, *profile_,
      *GetMutableDebugValue().EnsureDict("remove_placeholder_job"),
      *installed_placeholder_app_id_,
      WebAppManagementTypes({ConvertExternalInstallSourceToSource(
          install_options_.install_source)}));

  remove_placeholder_job_->Start(
      *all_apps_lock_,
      base::BindOnce(
          &ExternalAppResolutionCommand::OnPlaceholderUninstalledMaybeRelaunch,
          weak_ptr_factory_.GetWeakPtr()));
}

void ExternalAppResolutionCommand::OnPlaceholderUninstalledMaybeRelaunch(
    webapps::UninstallResultCode result) {
  remove_placeholder_job_ = std::nullopt;
  GetMutableDebugValue().Set("placeholder_uninstall_result",
                             base::ToString(result));
  if (!relaunch_app_after_placeholder_uninstall_) {
    CompleteAndSelfDestruct(
        CommandResult::kSuccess,
        PrepareResult(/*is_offline_install=*/false,
                      ExternallyManagedAppManager::InstallResult(
                          install_code_, app_id_, uninstalled_for_replace_)));
    return;
  }

  provider().ui_manager().NotifyAppRelaunchState(
      *installed_placeholder_app_id_, app_id_, web_app_info_->title.value(),
      profile_->GetWeakPtr(), AppRelaunchState::kAppAboutToRelaunch);
  provider().ui_manager().LaunchWebApp(
      apps::AppLaunchParams(app_id_,
                            apps::LaunchContainer::kLaunchContainerNone,
                            ui::mojom::WindowOpenDisposition::kUnknown,
                            apps::LaunchSource::kFromChromeInternal),
      LaunchWebAppWindowSetting::kOverrideWithWebAppConfig, *profile_,
      base::BindOnce(&ExternalAppResolutionCommand::OnLaunch,
                     weak_ptr_factory_.GetWeakPtr()),
      *all_apps_lock_);
}

void ExternalAppResolutionCommand::OnLaunch(
    base::WeakPtr<BrowserWindowInterface>,
    base::WeakPtr<content::WebContents>,
    apps::LaunchContainer,
    base::Value debug_value) {
  GetMutableDebugValue().Set("launch", std::move(debug_value));
  provider().ui_manager().NotifyAppRelaunchState(
      *installed_placeholder_app_id_, app_id_, web_app_info_->title.value(),
      profile_->GetWeakPtr(), AppRelaunchState::kAppRelaunched);
  CompleteAndSelfDestruct(
      CommandResult::kSuccess,
      PrepareResult(/*is_offline_install=*/false,
                    ExternallyManagedAppManager::InstallResult(
                        install_code_, app_id_, uninstalled_for_replace_)));
}

void ExternalAppResolutionCommand::OnPlaceHolderAppLockAcquired() {
  CHECK(apps_lock_);
  // This is the entry point for the placeholder installation path. It is
  // called after the initial URL load has failed and we have acquired a lock
  // for the placeholder app ID.
  CHECK(apps_lock_->IsGranted());
  if (on_lock_upgraded_callback_for_testing_) {
    std::move(on_lock_upgraded_callback_for_testing_).Run();
  }

  // TODO(b/300878868): Use the manifest id specified in the
  // `WebAppInstallForceList` to generate the placeholder app id. This is
  // needed to make sure an in-place installation can be done.
  install_placeholder_job_.emplace(
      &profile_.get(),
      *GetMutableDebugValue().EnsureDict("install_placeholder_job"),
      install_options_,
      base::BindOnce(&ExternalAppResolutionCommand::OnPlaceHolderInstalled,
                     weak_ptr_factory_.GetWeakPtr()),
      *apps_lock_);
  install_placeholder_job_->Start();
}

void ExternalAppResolutionCommand::OnPlaceHolderInstalled(
    webapps::InstallResultCode code,
    webapps::AppId app_id) {
  install_placeholder_job_ = std::nullopt;
  app_id_ = app_id;
  install_code_ = code;
  GetMutableDebugValue().Set("new_placeholder_app_id", app_id_);
  GetMutableDebugValue().Set("placeholder_install_code",
                             base::ToString(install_code_));

  uninstall_and_replace_job_.emplace(
      &profile_.get(),
      *GetMutableDebugValue().EnsureDict("uninstall_and_replace_job"),
      *apps_lock_, install_options_.uninstall_and_replace, app_id,
      base::BindOnce(
          &ExternalAppResolutionCommand::OnUninstallAndReplaceCompleted,
          weak_ptr_factory_.GetWeakPtr(), /*is_offline_install=*/false));
  uninstall_and_replace_job_->Start();
}

void ExternalAppResolutionCommand::InstallFromInfo() {
  // This is the entry point for the offline installation path. It is called
  // when the initial URL load fails and we are not installing a placeholder,
  // or when `only_use_app_info_factory` is true.
  install_params_ = ConvertExternalInstallOptionsToParams(install_options_);
  CHECK(install_params_.has_value());

  // Do not fetch web_app_origin_association data over network.
  if (install_options_.only_use_app_info_factory) {
    install_params_->skip_origin_association_validation = true;
  }

  if (!install_options_.app_info_factory) {
    Abort(webapps::InstallResultCode::kGetWebAppInstallInfoFailed);
    return;
  }

  web_app_info_ = install_options_.app_info_factory.Run();

  if (!web_app_info_) {
    Abort(webapps::InstallResultCode::kGetWebAppInstallInfoFailed);
    return;
  }

  base::Extend(web_app_info_->additional_search_terms,
               std::move(install_params_->additional_search_terms));
  web_app_info_->install_url = install_params_->install_url;

  // External installs are considered trusted, all manifest icons can be used
  // as trusted ones.
  // Do note that we don't set the trusted icon bitmaps here. That will be
  // set consequently inside the `InstallFromInfoJob` called below, which takes
  // care of generating icon bitmaps for all sizes first if they're not
  // available.
  CHECK(webapps::InstallableMetrics::IsInstallSurfaceConsideredTrusted(
            install_surface_),
        base::NotFatalUntil::M155)
      << install_surface_;
  web_app_info_->trusted_icons = web_app_info_->manifest_icons;

  if (!web_app_info_->scope.is_valid() ||
      !url::IsSameOriginWith(web_app_info_->scope,
                             web_app_info_->start_url()) ||
      !base::StartsWith(web_app_info_->start_url().spec(),
                        web_app_info_->scope.spec(),
                        base::CompareCase::SENSITIVE)) {
    DLOG(ERROR) << "Invalid scope "
                << web_app_info_->scope.possibly_invalid_spec()
                << " for start_url " << web_app_info_->start_url();
    web_app_info_->scope = web_app_info_->start_url().GetWithoutFilename();
  }

  if (!apps_lock_) {
    apps_lock_ = std::make_unique<SharedWebContentsWithAppLock>();
    command_manager()->lock_manager().UpgradeAndAcquireLock(
        std::move(web_contents_lock_), *apps_lock_,
        {GenerateAppIdFromManifestId(web_app_info_->manifest_id())},
        base::BindOnce(
            &ExternalAppResolutionCommand::OnInstallFromInfoAppLockAcquired,
            weak_ptr_factory_.GetWeakPtr()));
    return;
  }
  CHECK(apps_lock_->IsGranted());
  OnInstallFromInfoAppLockAcquired();
}

void ExternalAppResolutionCommand::OnInstallFromInfoAppLockAcquired() {
  CHECK(apps_lock_);
  CHECK(apps_lock_->IsGranted());

  install_from_info_job_.emplace(
      &profile_.get(),
      *GetMutableDebugValue().EnsureDict("install_from_info_job"),
      std::move(web_app_info_),
      /*overwrite_existing_manifest_fields=*/install_params_->force_reinstall,
      install_surface_, *install_params_,
      base::BindOnce(&ExternalAppResolutionCommand::OnInstallFromInfoCompleted,
                     weak_ptr_factory_.GetWeakPtr()));
  install_from_info_job_->Start(apps_lock_.get(), apps_lock_.get());
}

void ExternalAppResolutionCommand::OnInstallFromInfoCompleted(
    webapps::AppId app_id,
    webapps::InstallResultCode code) {
  install_from_info_job_ = std::nullopt;
  app_id_ = app_id;
  install_code_ = code;
  GetMutableDebugValue().Set("install_from_info_app_id", app_id_);
  GetMutableDebugValue().Set("install_from_info_install_code",
                             base::ToString(install_code_));

  bool successful_install_from_info = webapps::IsSuccess(code);
  GetMutableDebugValue().Set("successful_install_from_info",
                             successful_install_from_info);
  if (!successful_install_from_info) {
    Abort(code);
    return;
  }

  webapps::InstallableMetrics::TrackInstallResult(successful_install_from_info,
                                                  install_surface_);

  uninstall_and_replace_job_.emplace(
      &profile_.get(),
      *GetMutableDebugValue().EnsureDict("uninstall_and_replace_job"),
      *apps_lock_, install_options_.uninstall_and_replace, app_id,
      base::BindOnce(
          &ExternalAppResolutionCommand::OnUninstallAndReplaceCompleted,
          weak_ptr_factory_.GetWeakPtr(), /*is_offline_install=*/true));
  uninstall_and_replace_job_->Start();
}

void ExternalAppResolutionCommand::OnUninstallAndReplaceCompleted(
    bool is_offline_install,
    bool uninstall_triggered) {
  uninstall_and_replace_job_ = std::nullopt;
  GetMutableDebugValue().Set("uninstalled_for_replace", uninstall_triggered);
  CompleteAndSelfDestruct(
      webapps::IsSuccess(install_code_) ? CommandResult::kSuccess
                                        : CommandResult::kFailure,
      PrepareResult(is_offline_install,
                    ExternallyManagedAppManager::InstallResult(
                        install_code_, app_id_, uninstall_triggered)));
}

void ExternalAppResolutionCommand::TryAppInfoFactoryOnFailure(
    ExternallyManagedAppManager::InstallResult result) {
  GetMutableDebugValue().Set("retry_app_info_factory_on_failure",
                             base::ToString(result.code));

  if (!webapps::IsSuccess(result.code) && install_options_.app_info_factory) {
    InstallFromInfo();
    return;
  }

  Abort(result.code);
}

ExternallyManagedAppManager::InstallResult
ExternalAppResolutionCommand::PrepareResult(
    bool is_offline_install,
    ExternallyManagedAppManager::InstallResult result) {
  GetMutableDebugValue().Set("is_offline_install", is_offline_install);
  GetMutableDebugValue().Set("result_code", base::ToString(result.code));
  if (!IsSuccess(result.code)) {
    result.app_id = std::nullopt;
    return result;
  }

  if (is_offline_install) {
    result.code =
        install_options_.only_use_app_info_factory
            ? webapps::InstallResultCode::kSuccessOfflineOnlyInstall
            : webapps::InstallResultCode::kSuccessOfflineFallbackInstall;
  }
  return result;
}

}  // namespace web_app
