// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WEB_APPLICATIONS_COMMANDS_INSTALL_FROM_SYNC_COMMAND_H_
#define CHROME_BROWSER_WEB_APPLICATIONS_COMMANDS_INSTALL_FROM_SYNC_COMMAND_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "chrome/browser/web_applications/commands/web_app_command.h"
#include "chrome/browser/web_applications/jobs/gather_migration_source_info_job.h"
#include "chrome/browser/web_applications/jobs/gather_migration_source_info_job_result.h"
#include "chrome/browser/web_applications/jobs/manifest_to_web_app_install_info_job.h"
#include "chrome/browser/web_applications/locks/shared_web_contents_with_app_lock.h"
#include "chrome/browser/web_applications/mojom/user_display_mode.mojom.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_icon_operations.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_install_params.h"
#include "chrome/browser/web_applications/web_app_logging.h"
#include "components/webapps/browser/installable/installable_logging.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "url/gurl.h"

class Profile;

namespace content {
class Page;
}  // namespace content

namespace webapps {
class WebAppUrlLoader;
enum class WebAppUrlLoaderResult;
}  // namespace webapps

namespace web_app {

class FinalizeInstallOrUpdateJob;
class WebAppDataRetriever;

// Installs a web app using data from sync. This command will first try to
// fetch a manifest from the app's start URL to get the latest metadata. If that
// fails, it will fall back to using the information provided from sync data to
// ensure the app is installed.
class InstallFromSyncCommand
    : public WebAppCommand<SharedWebContentsWithAppLock,
                           const webapps::AppId&,
                           webapps::InstallResultCode> {
 public:
  struct Params {
    Params() = delete;
    ~Params();
    Params(const Params&);
    Params(const webapps::AppId& app_id,
           const webapps::ManifestId& manifest_id,
           const GURL& start_url,
           const std::string& title,
           const GURL& scope,
           const std::optional<SkColor>& theme_color,
           const std::optional<mojom::UserDisplayMode>& user_display_mode,
           const std::vector<apps::IconInfo>& manifest_icons,
           const std::vector<apps::IconInfo>& trusted_icons,
           const std::optional<webapps::ManifestId>& migrated_from_manifest_id);
    const webapps::AppId app_id;
    const webapps::ManifestId manifest_id;
    const GURL start_url;
    const std::string title;
    const GURL scope;
    const std::optional<SkColor> theme_color;
    const std::optional<mojom::UserDisplayMode> user_display_mode;
    const std::vector<apps::IconInfo> manifest_icons;
    const std::vector<apps::IconInfo> trusted_icons;
    const std::optional<webapps::ManifestId> migrated_from_manifest_id;
  };
  using DataRetrieverFactory =
      base::RepeatingCallback<std::unique_ptr<WebAppDataRetriever>()>;

  InstallFromSyncCommand(Profile* profile,
                         const Params& params,
                         OnceInstallCallback install_callback);
  ~InstallFromSyncCommand() override;

  void SetFallbackTriggeredForTesting(
      base::OnceCallback<void(webapps::InstallResultCode code)> callback);

  // WebAppCommand:
 protected:
  void StartWithLock(
      std::unique_ptr<SharedWebContentsWithAppLock> lock) override;

 private:
  void OnWebAppUrlLoadedGetWebAppInstallInfo(
      webapps::WebAppUrlLoaderResult result);

  void OnGetWebAppInstallInfo(std::unique_ptr<WebAppInstallInfo> web_app_info);

  void OnDidPerformInstallableCheck(
      std::unique_ptr<WebAppInstallInfo> page_info,
      std::optional<blink::Manifest> opt_manifest,
      bool valid_manifest_for_web_app,
      webapps::InstallableStatusCode error_code,
      std::optional<blink::mojom::ManifestRequestResult>
          manifest_request_result);

  enum class FinalizeMode { kNormalWebAppInfo, kFallbackWebAppInfo };

  void OnWebAppInstallInfoRetrievedMergeAndFinalizeInstall(
      std::unique_ptr<WebAppInstallInfo> install_info);

  void OnIconsRetrievedForFallbackInfo(
      IconsDownloadedResult result,
      IconsMap icons_map,
      DownloadedIconsHttpResults icons_http_results);

  void CheckForMigrationAndGatherInfo(FinalizeMode mode);
  void OnMigrationSourceInfoGathered(
      FinalizeMode mode,
      std::optional<GatherMigrationSourceInfoJobResult> migration_source_info);

  void FinalizeInstall(FinalizeMode mode);

  void OnInstallFinalized(FinalizeMode mode,
                          const webapps::AppId& app_id,
                          webapps::InstallResultCode code);

  void InstallFallback(webapps::InstallResultCode error_code);

  void OnPreparedForFallbackIconDownload(IconUrlSizeSet icon_urls,
                                         webapps::WebAppUrlLoaderResult result);

  void ReportResultAndDestroy(const webapps::AppId& app_id,
                              webapps::InstallResultCode code);

  std::unique_ptr<SharedWebContentsWithAppLock> lock_;

  const raw_ptr<Profile> profile_;
  const Params params_;

  // The app id of the app that this app is migrated from, if any.
  std::optional<webapps::AppId> source_app_id_;
  std::optional<GatherMigrationSourceInfoJobResult> migration_source_info_;

  std::unique_ptr<webapps::WebAppUrlLoader> url_loader_;
  std::unique_ptr<WebAppDataRetriever> data_retriever_;
  std::unique_ptr<ManifestToWebAppInstallInfoJob> manifest_to_install_info_job_;
  base::WeakPtr<content::Page> loaded_page_;
  std::unique_ptr<GatherMigrationSourceInfoJob>
      gather_migration_source_info_job_;
  std::unique_ptr<FinalizeInstallOrUpdateJob> install_job_;

  std::unique_ptr<WebAppInstallInfo> install_info_;
  std::unique_ptr<WebAppInstallInfo> fallback_install_info_;

  base::OnceCallback<void(webapps::InstallResultCode code)>
      fallback_triggered_for_testing_;

  base::WeakPtrFactory<InstallFromSyncCommand> weak_ptr_factory_{this};
};

}  // namespace web_app

#endif  // CHROME_BROWSER_WEB_APPLICATIONS_COMMANDS_INSTALL_FROM_SYNC_COMMAND_H_
