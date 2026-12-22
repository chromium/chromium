// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WEB_APPLICATIONS_WEB_INSTALL_SERVICE_IMPL_H_
#define CHROME_BROWSER_WEB_APPLICATIONS_WEB_INSTALL_SERVICE_IMPL_H_

#include <optional>
#include <vector>

#include "base/auto_reset.h"
#include "base/functional/callback_helpers.h"
#include "base/gtest_prod_util.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/web_applications/model/parse_manifest_result.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/document_service.h"
#include "content/public/browser/permission_result.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "services/network/public/mojom/url_loader_network_service_observer.mojom-forward.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "third_party/blink/public/mojom/manifest/manifest_manager.mojom-forward.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom.h"
#include "third_party/blink/public/mojom/web_install/web_install.mojom.h"
#include "url/gurl.h"

namespace content {
class Page;
class WebContents;
}  // namespace content

namespace webapps {
enum class InstallResultCode;
enum class InstallableStatusCode;
class MlInstallOperationTracker;
}  // namespace webapps
namespace web_app {
class AppLock;
struct IconMetadataFromDisk;
class WebAppDataRetriever;
class WebInstallManifestFetcher;
enum class WebInstallManifestFetchError;

// Result codes for Web Install API results.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(WebInstallServiceResult)
enum class WebInstallServiceResult {
  kSuccess = 0,
  kSuccessAlreadyInstalled = 1,
  kUnexpectedFailure = 2,
  kPermissionDenied = 3,
  kUnsupportedProfile = 4,
  kCanceledByUser = 5,
  kInstallCommandFailed = 6,
  kNoCustomManifestId = 7,
  kManifestIdMismatch = 8,
  kInstallInProgress = 9,
  kNoManifestIcons = 10,
  // Recorded when the browser rejects an install request upfront because the
  // initiating frame lacks transient user activation.
  kMissingUserActivation = 11,
  // Insert new values above this line.
  kMaxValue = kMissingUserActivation,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/webapps/enums.xml:WebInstallServiceResult)

// Install types for the Web Install API.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(WebInstallServiceType)
enum class WebInstallServiceType {
  kCurrentDocument = 0,
  kBackgroundDocument = 1,
  // Insert new values above this line.
  kMaxValue = kBackgroundDocument,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/webapps/enums.xml:WebInstallServiceType)

// Wraps `InstallFromManifestCallback` to record result UMA/UKMs and release the
// install-in-progress guard before running the blink callback.
using InstallFromManifestCallbackWithMetrics =
    base::OnceCallback<void(web_app::WebInstallServiceResult,
                            blink::mojom::WebInstallServiceResult)>;

// Service side implementation for the Blink Web Install API. Installs either
// the current document or a background app fetched directly from its manifest.
class WebInstallServiceImpl
    : public content::DocumentService<blink::mojom::WebInstallService>,
      public content::WebContentsObserver {
 public:
  WebInstallServiceImpl(
      content::RenderFrameHost& render_frame_host,
      mojo::PendingReceiver<blink::mojom::WebInstallService> receiver,
      base::SelfDeletingPassKey key);
  WebInstallServiceImpl(const WebInstallServiceImpl&) = delete;
  WebInstallServiceImpl& operator=(const WebInstallServiceImpl&) = delete;

  static void CreateIfAllowed(
      content::RenderFrameHost* render_frame_host,
      mojo::PendingReceiver<blink::mojom::WebInstallService> receiver);

  // Test-only overrides for rate limiting constants.
  static base::AutoReset<size_t> SetMaxCrossOriginQueriesForTesting(
      size_t max_queries);
  static base::AutoReset<base::TimeDelta>
  SetMinCrossOriginQueryIntervalForTesting(base::TimeDelta interval);

  // blink::mojom::WebInstallService:
  // TODO(crbug.com/485281836): Only explicit manifest IDs are supported for
  // now. Re-evaluate current document and manifest-only lookups when
  // implementing this.
  void IsInstalled(blink::mojom::ManifestInstallOptionsPtr options,
                   IsInstalledCallback callback) override;
  void InstallFromManifest(blink::mojom::ManifestInstallOptionsPtr options,
                           InstallFromManifestCallback callback) override;
  void ElementInstallFromManifest(
      blink::mojom::ManifestInstallOptionsPtr options,
      InstallFromManifestCallback callback) override;

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override;

 private:
  FRIEND_TEST_ALL_PREFIXES(WebInstallServiceImplTest,
                           MissingLaunchIconAfterRead);

  // Browser-side validation failure reasons returned by
  // `ValidateInstallRequest()`. Note that `kPermissionsPolicyDisallowed`
  // terminates the renderer via `ReportBadMessageAndDeleteThis()`.
  enum class InstallValidationError {
    kFrameInactive,
    kUnsupportedContext,
    kPermissionsPolicyDisallowed,
    kInstallInProgress,
    kMissingUserActivation,
    kPermissionDenied,
  };

  // Shared entry point for `InstallFromManifest()` and
  // `ElementInstallFromManifest()` after feature-flag verification. Validates
  // preconditions, centralizes error/bad-message dispatch, and starts either
  // the manifest URL flow or current-document flow.
  void StartInstallRequest(blink::mojom::ManifestInstallOptionsPtr options,
                           InstallFromManifestCallback callback,
                           bool triggered_from_element);

  // Validates browser-side trust boundaries (active frame, Permissions Policy,
  // concurrent install guard, transient user activation, and non-ignorable
  // permission denials) before starting any install flow.
  base::expected<void, InstallValidationError> ValidateInstallRequest();

  // Internal entry point for the manifest URL install flow. Acquires the
  // install-in-progress guard and wraps the callback so the guard is
  // released on every exit path.
  void InstallFromManifestInternal(
      blink::mojom::ManifestInstallOptionsPtr options,
      InstallFromManifestCallback callback,
      bool triggered_from_element);

  // Internal entry point for the no-argument API signature. Acquires the
  // install-in-progress guard and wraps the callback so the guard is released
  // on every exit path.
  void InstallCurrentDocumentInternal(InstallFromManifestCallback callback,
                                      bool triggered_from_element);

  ~WebInstallServiceImpl() override;

  // Manages `install_in_progress_`.
  bool IsInstallInProgress() const;
  bool IsInitiatingPageGoneOrChanged() const;
  base::ScopedClosureRunner ReserveInstallInProgress();
  void ReleaseInstallInProgress();
  mojo::PendingRemote<network::mojom::URLLoaderNetworkServiceObserver>
  CreateURLLoaderNetworkObserver();

  // Runs the actual registrar lookup for `IsInstalled` and replies via
  // `callback`. Posted with a delay for cross-origin queries, and invoked
  // synchronously for same-origin queries.
  void RunIsInstalledLookup(webapps::ManifestId manifest_id,
                            IsInstalledCallback callback);

  void RequestWebInstallPermission(
      base::OnceCallback<void(const std::vector<content::PermissionResult>&)>
          callback);

  void OnDidCheckInstallabilityForCurrentDocumentInstall(
      InstallFromManifestCallbackWithMetrics callback_with_metrics,
      base::WeakPtr<WebAppDataRetriever> data_retriever,
      std::optional<GURL> linked_manifest_url,
      std::optional<blink::Manifest> manifest,
      bool valid_manifest_for_web_app,
      webapps::InstallableStatusCode error_code,
      std::optional<blink::mojom::ManifestRequestResult>
          manifest_request_result);

  void RecheckInstalledAppMaybeLaunch(
      InstallFromManifestCallbackWithMetrics callback_with_metrics,
      webapps::AppId installed_app_id,
      content::WebContents* web_contents,
      AppLock& lock,
      base::DictValue& debug_value);

  void OnIntentPickerMaybeLaunched(
      InstallFromManifestCallbackWithMetrics callback_with_metrics,
      webapps::AppId app_id,
      bool user_chose_to_open);

  // Callback for when InstallFromManifest's fetch completes. `install_tracker`
  // holds the registered current-install state for the web contents; dropping
  // it on any failure path releases the registration.
  void OnManifestFetched(
      InstallFromManifestCallbackWithMetrics callback_with_metrics,
      blink::mojom::ManifestInstallOptionsPtr options,
      std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
      bool triggered_from_element,
      bool can_report_devtools_issue,
      base::expected<std::string, WebInstallManifestFetchError> result);

  // Callback for when the manifest parse command completes.
  void OnManifestParsed(
      InstallFromManifestCallbackWithMetrics callback_with_metrics,
      blink::mojom::ManifestInstallOptionsPtr options,
      std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
      bool triggered_from_element,
      bool can_report_devtools_issue,
      ParseManifestResult parse_result);

  void OnManifestInstallNotSupportedDialogClosed(
      InstallFromManifestCallbackWithMetrics callback_with_metrics);

  // Callback for when the manifest URL permission prompt completes.
  void OnManifestPermissionDecided(
      InstallFromManifestCallbackWithMetrics callback_with_metrics,
      blink::mojom::ManifestInstallOptionsPtr options,
      std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
      blink::Manifest manifest,
      const std::vector<content::PermissionResult>& permission_result);

  // Shared "permission granted, proceed to install" step for the manifest URL
  // flow.
  void ContinueManifestInstall(
      InstallFromManifestCallbackWithMetrics callback_with_metrics,
      blink::mojom::ManifestInstallOptionsPtr options,
      std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
      blink::Manifest manifest);

  // Callback for when the manifest URL install command completes.
  void OnAppInstalledFromManifest(
      InstallFromManifestCallbackWithMetrics callback_with_metrics,
      const webapps::AppId& app_id,
      webapps::InstallResultCode code);

  // Manifest URL launch flow (already-installed app). The installed app's
  // trusted icon has been read from disk.
  void OnManifestLaunchIconRead(
      InstallFromManifestCallbackWithMetrics callback_with_metrics,
      webapps::AppId app_id,
      std::u16string app_title,
      std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
      IconMetadataFromDisk icon_metadata);

  // Rechecks eligibility under the app lock after the icon read and masking.
  void OnManifestLaunchIconFinalized(
      InstallFromManifestCallbackWithMetrics callback_with_metrics,
      webapps::AppId app_id,
      std::u16string app_title,
      std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
      const SkBitmap icon_to_use);

  void ShowManifestLaunchDialogWithLock(
      InstallFromManifestCallbackWithMetrics callback_with_metrics,
      webapps::AppId app_id,
      std::u16string app_title,
      std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
      SkBitmap icon,
      AppLock& lock,
      base::DictValue& debug_value);

  // Used by the launch dialog to report whether the user accepted the launch.
  void OnManifestLaunchDialogClosed(
      InstallFromManifestCallbackWithMetrics callback_with_metrics,
      webapps::AppId app_id,
      std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
      bool accepted);

  // Only one install can be in progress at a time.
  bool install_in_progress_ = false;

  const content::GlobalRenderFrameHostId frame_routing_id_;
  GURL last_committed_url_;
  // Captured when an install is received and passed to the install command to
  // ensure the initiating page has not navigated away.
  base::WeakPtr<content::Page> initiating_page_;
  // Latches any primary page change during a manifest install so that
  // restoring the initiating page from the back-forward cache cannot resume
  // the flow.
  bool initiating_page_changed_during_install_ = false;
  // Active data retrievers. They are destroyed when this service is destroyed
  // or when their callback completes.
  absl::flat_hash_set<std::unique_ptr<WebAppDataRetriever>> data_retrievers_;

  // Running count of cross-origin query attempts (not accepts).
  size_t cross_origin_query_count_ = 0;

  // The earliest TimeTicks at which the next cross-origin lookup is allowed to
  // run; it advances monotonically each time a lookup is scheduled, paced by
  // `g_min_cross_origin_query_interval`.
  base::TimeTicks next_cross_origin_query_dispatch_time_;

  // Active manifest fetcher for InstallFromManifest. Destroyed when the
  // fetch completes or this service is destroyed.
  std::unique_ptr<WebInstallManifestFetcher> manifest_fetcher_;

  base::WeakPtrFactory<web_app::WebInstallServiceImpl> weak_ptr_factory_{this};
};

}  // namespace web_app

#endif  // CHROME_BROWSER_WEB_APPLICATIONS_WEB_INSTALL_SERVICE_IMPL_H_
