// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_IWA_DEV_IWA_DEV_PAGE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_IWA_DEV_IWA_DEV_PAGE_HANDLER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <variant>

#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "base/types/optional_ref.h"
#include "chrome/browser/ui/webui/iwa_dev/iwa_dev.mojom.h"
#include "chrome/browser/web_applications/isolated_web_apps/commands/install_isolated_web_app_command.h"
#include "chrome/browser/web_applications/isolated_web_apps/commands/isolated_web_app_apply_update_command.h"
#include "chrome/browser/web_applications/isolated_web_apps/update/isolated_web_app_update_check_and_prepare_task.h"
#include "chrome/browser/web_applications/isolated_web_apps/update/isolated_web_app_update_manager.h"
#include "chrome/browser/web_applications/web_app_install_manager_observer.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "url/gurl.h"

class Profile;

namespace content {
class WebUI;
class WebContents;
}  // namespace content

namespace web_app {
class WebAppInstallManager;
class WebAppProvider;
}  // namespace web_app

// Handles API requests from chrome://iwa-dev page by implementing
// iwa_dev::mojom::PageHandler.
class IwaDevPageHandler
    : public iwa_dev::mojom::PageHandler,
      public web_app::WebAppInstallManagerObserver,
      public web_app::IsolatedWebAppUpdateManager::Observer {
 public:
  static constexpr base::TimeDelta kDefaultWindowCloseTimeout =
      base::Seconds(5);

  IwaDevPageHandler(
      content::WebUI* web_ui,
      mojo::PendingRemote<iwa_dev::mojom::Page> page,
      mojo::PendingReceiver<iwa_dev::mojom::PageHandler> receiver);

  IwaDevPageHandler(const IwaDevPageHandler&) = delete;
  IwaDevPageHandler& operator=(const IwaDevPageHandler&) = delete;

  ~IwaDevPageHandler() override;

  void SetWindowCloseTimeoutForTesting(base::TimeDelta timeout) {
    window_close_timeout_ = timeout;
  }

  // iwa_dev::mojom::PageHandler:
  void GetInstalledAppsInfo(GetInstalledAppsInfoCallback callback) override;
  void InstallAppFromDevProxy(const GURL& url,
                              InstallAppFromDevProxyCallback callback) override;
  void InstallAppFromUpdateManifest(
      const GURL& web_bundle_url,
      iwa_dev::mojom::UpdateInfoPtr update_info,
      InstallAppFromUpdateManifestCallback callback) override;
  void LaunchApp(const std::string& app_id,
                 LaunchAppCallback callback) override;
  void ParseUpdateManifestFromUrl(
      const GURL& update_manifest_url,
      ParseUpdateManifestFromUrlCallback callback) override;
  void RestartBrowser() override;
  void SelectLocalWebBundle(SelectLocalWebBundleCallback callback) override;
  void StageDroppedLocalWebBundle(
      StageDroppedLocalWebBundleCallback callback) override;
  void InstallStagedLocalWebBundle(
      InstallStagedLocalWebBundleCallback callback) override;
  void ClearStagedLocalWebBundle() override;
  void NotifyDragBundleEnter() override;
  void NotifyDragBundleLeave() override;
  void SelectAndUpdateAppFromLocalWebBundle(
      const std::string& app_id,
      SelectAndUpdateAppFromLocalWebBundleCallback callback) override;
  void SetIwaDevModeEnabled(bool enabled,
                            SetIwaDevModeEnabledCallback callback) override;
  void SetUpdateChannel(const std::string& app_id,
                        const std::string& update_channel,
                        SetUpdateChannelCallback callback) override;
  void UninstallApp(const std::string& app_id,
                    UninstallAppCallback callback) override;
  void UpdateDevProxyInstalledApp(
      const std::string& app_id,
      UpdateDevProxyInstalledAppCallback callback) override;
  void UpdateManifestInstalledApp(
      const std::string& app_id,
      iwa_dev::mojom::UpdateManifestOptionsPtr options,
      UpdateManifestInstalledAppCallback callback) override;
  void ApplyPendingUpdate(const std::string& app_id,
                          ApplyPendingUpdateCallback callback) override;

  // web_app::WebAppInstallManagerObserver:
  void OnWebAppInstalled(const webapps::AppId& app_id) override;
  void OnWebAppManifestUpdated(const webapps::AppId& app_id) override;
  void OnWebAppWillBeUninstalled(const webapps::AppId& app_id) override;
  void OnWebAppInstallManagerDestroyed() override;

  // web_app::IsolatedWebAppUpdateManager::Observer:
  void OnUpdateDiscoverAndPrepareTaskCompleted(
      const webapps::AppId& app_id,
      web_app::IwaUpdateCheckAndPrepareResult status) override;
  void OnPendingUpdatePrepared(const webapps::AppId& app_id) override;
  void OnUpdateApplyTaskCompleted(
      const webapps::AppId& app_id,
      web_app::IsolatedWebAppApplyUpdateCommandResult status) override;

 private:
  class LocalBundleSelectListener;

  using SelectLocalBundleResult =
      base::expected<base::FilePath, mojo_base::mojom::ErrorPtr>;

  void PromptUserForLocalWebBundle(
      base::OnceCallback<void(SelectLocalBundleResult)> callback);

  void OnLocalBundleSelectedForStaging(SelectLocalWebBundleCallback callback,
                                       SelectLocalBundleResult path);
  void OnInstallStagedLocalWebBundleCompleted(
      InstallStagedLocalWebBundleCallback callback,
      base::expected<web_app::InstallIsolatedWebAppCommandSuccess, std::string>
          result);
  void OnLocalBundleSelectedForUpdate(
      const std::string& app_id,
      SelectAndUpdateAppFromLocalWebBundleCallback callback,
      SelectLocalBundleResult path);

  void ApplyDevModeUpdate(
      const std::string& app_id,
      base::optional_ref<const web_app::IwaSourceDevModeWithFileOp> location,
      base::OnceCallback<void(base::expected<iwa_dev::mojom::UpdateResultPtr,
                                             mojo_base::mojom::ErrorPtr>)>
          callback);

  void OnLocalDevModeUpdateCompleted(
      const webapps::AppId& app_id,
      base::OnceCallback<void(base::expected<iwa_dev::mojom::UpdateResultPtr,
                                             mojo_base::mojom::ErrorPtr>)>
          callback,
      base::expected<
          web_app::IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess,
          std::string> result);

  void OnPendingUpdateWindowsClosed(const webapps::AppId& app_id,
                                    uint64_t wait_id);
  void OnPendingUpdateWindowCloseTimeout(const webapps::AppId& app_id,
                                         uint64_t wait_id);
  void CompletePendingWindowCloseWait(
      const webapps::AppId& app_id,
      base::expected<std::monostate, mojo_base::mojom::ErrorPtr> result,
      std::optional<uint64_t> expected_wait_id = std::nullopt);

  std::optional<UpdateManifestInstalledAppCallback> TakeManifestUpdateRequest(
      const webapps::AppId& app_id);

  base::expected<const web_app::WebApp*, mojo_base::mojom::ErrorPtr>
  GetInstalledAppById(const std::string& app_id);

  bool NotifyAppUpdated(const webapps::AppId& app_id);

  bool IsDevModeAppOrSubApp(const webapps::AppId& app_id) const;

  iwa_dev::mojom::IwaDevModeAppInfoPtr MapToMojomIwaDevModeAppInfo(
      const web_app::WebApp& app) const;

  std::vector<iwa_dev::mojom::SubAppInfoPtr> GetDevModeSubAppsInfo(
      const webapps::AppId& parent_app_id) const;

  const web_app::WebApp& GetParentApp(const web_app::WebApp& sub_app) const;

  const raw_ref<Profile> profile_;
  const raw_ref<web_app::WebAppProvider> provider_;
  const raw_ref<content::WebContents> web_contents_;
  mojo::Receiver<iwa_dev::mojom::PageHandler> receiver_;
  mojo::Remote<iwa_dev::mojom::Page> page_;
  base::ScopedObservation<web_app::WebAppInstallManager,
                          web_app::WebAppInstallManagerObserver>
      install_observation_{this};
  base::ScopedObservation<web_app::IsolatedWebAppUpdateManager,
                          web_app::IsolatedWebAppUpdateManager::Observer>
      update_observation_{this};

  struct PendingManifestUpdateRequest {
    UpdateManifestInstalledAppCallback callback;
    bool waiting_for_apply = false;
  };

  // Maps in-flight update requests for manifest-installed apps by AppId to
  // their Mojo completion callbacks and lifecycle state. Multiple parallel
  // requests for the same app are rejected.
  base::flat_map<webapps::AppId, PendingManifestUpdateRequest>
      manifest_update_requests_;

  struct PendingWindowCloseWait {
    PendingWindowCloseWait(uint64_t id, ApplyPendingUpdateCallback callback);
    ~PendingWindowCloseWait();

    uint64_t id;
    ApplyPendingUpdateCallback callback;
    base::OneShotTimer timeout_timer;
  };

  // Maps in-flight `ApplyPendingUpdate()` requests waiting for app windows to
  // close by AppId to their Mojo callback and timeout timer.
  base::flat_map<webapps::AppId, std::unique_ptr<PendingWindowCloseWait>>
      pending_window_close_waits_;
  uint64_t next_window_close_wait_id_ = 0;
  base::TimeDelta window_close_timeout_ = kDefaultWindowCloseTimeout;

  // Counts in-flight synchronous local dev-mode update RPCs per AppId so
  // `OnUpdateApplyTaskCompleted` avoids duplicating errors already returned to
  // the calling RPC.
  base::flat_map<webapps::AppId, int> in_flight_local_update_counts_;

  // The path of a selected or dropped bundle that is currently staged and ready
  // to be installed via `InstallStagedLocalWebBundle()`.
  std::optional<base::FilePath> staged_bundle_path_;

  // Ephemeral path captured from `content::DropData` while a dragged bundle
  // hovers over the drop target, before the drop event commits it to
  // `staged_bundle_path_`.
  std::optional<base::FilePath> dragged_bundle_path_;

  base::WeakPtrFactory<IwaDevPageHandler> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_WEBUI_IWA_DEV_IWA_DEV_PAGE_HANDLER_H_
