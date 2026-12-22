// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/web_install_service_impl.h"

#include <algorithm>
#include <optional>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/web_applications/commands/parse_manifest_from_manifest_url_command.h"
#include "chrome/browser/web_applications/icons/icon_masker.h"
#include "chrome/browser/web_applications/locks/app_lock.h"
#include "chrome/browser/web_applications/model/app_installed_by.h"
#include "chrome/browser/web_applications/model/parse_manifest_result.h"
#include "chrome/browser/web_applications/model/web_install_manifest_fetch_error.h"
#include "chrome/browser/web_applications/os_integration/web_app_shortcut.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_filter.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_icon_manager.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_registry_update.h"
#include "chrome/browser/web_applications/web_app_sync_bridge.h"
#include "chrome/browser/web_applications/web_app_tab_helper.h"
#include "chrome/browser/web_applications/web_app_ui_manager.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "chrome/browser/web_applications/web_contents/web_app_data_retriever.h"
#include "chrome/browser/web_applications/web_contents/web_contents_manager.h"
#include "chrome/browser/web_applications/web_install_manifest_fetcher.h"
#include "components/permissions/permission_request.h"
#include "components/permissions/permission_util.h"
#include "components/ukm/app_source_url_recorder.h"
#include "components/webapps/browser/install_result_code.h"
#include "components/webapps/browser/installable/installable_logging.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "components/webapps/browser/installable/installable_params.h"
#include "components/webapps/browser/installable/ml_install_operation_tracker.h"
#include "components/webapps/browser/installable/ml_installability_promoter.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/connection_allowlist_util.h"
#include "content/public/browser/page.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_descriptor_util.h"
#include "content/public/browser/permission_request_description.h"
#include "content/public/browser/permission_result.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "net/base/isolation_info.h"
#include "net/base/url_util.h"
#include "net/cookies/site_for_cookies.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/cross_origin_embedder_policy.h"
#include "services/network/public/cpp/document_isolation_policy.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "services/network/public/mojom/client_security_state.mojom.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "services/network/public/mojom/url_loader_network_service_observer.mojom.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "third_party/blink/public/common/manifest/manifest_util.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"
#include "third_party/blink/public/mojom/devtools/inspector_issue.mojom.h"
#include "third_party/blink/public/mojom/manifest/manifest.mojom.h"
#include "third_party/blink/public/mojom/manifest/manifest_manager.mojom.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom.h"
#include "third_party/blink/public/mojom/web_install/web_install.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace web_app {

namespace {

using PermissionStatus = blink::mojom::PermissionStatus;

constexpr SquareSizePx kIconSizeForLaunchDialog = 32;
constexpr char kInstallApiResultUma[] = "WebApp.WebInstallApi.Result";
constexpr char kInstallApiTypeUma[] = "WebApp.WebInstallApi.InstallType";
constexpr char kInstallElementResultUma[] = "WebApp.WebInstallElement.Result";
constexpr char kInstallElementTypeUma[] =
    "WebApp.WebInstallElement.InstallType";

// Rate limiting defaults for cross-origin IsInstalled queries.
size_t g_max_cross_origin_queries = 100;
base::TimeDelta g_min_cross_origin_query_interval = base::Seconds(1);

bool IsUrlAllowedForWebInstall(const GURL& url) {
  return url.SchemeIs(url::kHttpsScheme) ||
         (url.SchemeIs(url::kHttpScheme) && net::IsLocalhost(url));
}

// Returns true when `render_frame_host` is embedded in an outer document or
// GuestView, or lives in a non-default StoragePartition. Profile-level browser
// manifest fetches use the default StoragePartition, so these contexts must
// fail cleanly instead of issuing requests on the wrong partition.
bool IsEmbeddedOrNonDefaultStoragePartition(
    content::RenderFrameHost& render_frame_host) {
  return render_frame_host.GetParentOrOuterDocumentOrEmbedder() != nullptr ||
         render_frame_host.GetStoragePartition() !=
             render_frame_host.GetBrowserContext()
                 ->GetDefaultStoragePartition();
}

std::optional<blink::mojom::WebInstallIssueReason> GetIssueReasonForFetchError(
    WebInstallManifestFetchError error) {
  switch (error) {
    case WebInstallManifestFetchError::kDownloadFailed:
      return blink::mojom::WebInstallIssueReason::kManifestNetworkError;
    case WebInstallManifestFetchError::kRedirected:
      return blink::mojom::WebInstallIssueReason::kManifestRedirectNotAllowed;
    case WebInstallManifestFetchError::kInvalidContentType:
      return blink::mojom::WebInstallIssueReason::kManifestInvalidContentType;
  }
}

std::optional<blink::mojom::WebInstallIssueReason> GetIssueReasonForParseError(
    ParseManifestError error) {
  switch (error) {
    case ParseManifestError::kEmptyOrInvalidManifest:
      return blink::mojom::WebInstallIssueReason::kManifestParsingError;
    case ParseManifestError::kStartUrlInvalid:
      return blink::mojom::WebInstallIssueReason::kStartUrlInvalid;
    case ParseManifestError::kManifestMissingNameOrShortName:
      return blink::mojom::WebInstallIssueReason::
          kManifestMissingNameOrShortName;
    case ParseManifestError::kInternalError:
      return std::nullopt;
  }
}

std::optional<blink::mojom::WebInstallIssueReason>
GetIssueReasonForInstallabilityError(
    webapps::InstallableStatusCode error,
    std::optional<blink::mojom::ManifestRequestResult>
        manifest_request_result) {
  switch (error) {
    case webapps::InstallableStatusCode::MANIFEST_PARSING_OR_NETWORK_ERROR:
      if (manifest_request_result ==
          blink::mojom::ManifestRequestResult::kManifestFailedToFetch) {
        return blink::mojom::WebInstallIssueReason::kManifestNetworkError;
      }
      if (manifest_request_result ==
          blink::mojom::ManifestRequestResult::kManifestFailedToParse) {
        return blink::mojom::WebInstallIssueReason::kManifestParsingError;
      }
      return blink::mojom::WebInstallIssueReason::
          kManifestParsingOrNetworkError;
    case webapps::InstallableStatusCode::START_URL_NOT_VALID:
      return blink::mojom::WebInstallIssueReason::kStartUrlInvalid;
    case webapps::InstallableStatusCode::MANIFEST_MISSING_NAME_OR_SHORT_NAME:
      return blink::mojom::WebInstallIssueReason::
          kManifestMissingNameOrShortName;
    default:
      return std::nullopt;
  }
}

void ReportWebInstallIssue(content::RenderFrameHost& render_frame_host,
                           std::optional<GURL> manifest_url,
                           blink::mojom::WebInstallIssueReason reason) {
  auto details = blink::mojom::InspectorIssueDetails::New();
  details->web_install_issue_details =
      blink::mojom::WebInstallIssueDetails::New(manifest_url, reason);
  render_frame_host.ReportInspectorIssue(blink::mojom::InspectorIssueInfo::New(
      blink::mojom::InspectorIssueCode::kWebInstallIssue, std::move(details)));
}

// Checks if an app is installed based on `manifest_id`.
std::optional<webapps::AppId> FindInstalledAppByManifestId(
    WebAppProvider& provider,
    const webapps::ManifestId& manifest_id) {
  webapps::AppId app_id = GenerateAppIdFromManifestId(manifest_id);
  if (provider.registrar_unsafe().AppMatches(
          app_id, WebAppFilter::IsAppSuggestedForMigration())) {
    return std::nullopt;
  }
  return provider.registrar_unsafe().AppMatches(
             app_id, WebAppFilter::LaunchableFromInstallApi())
             ? std::make_optional(app_id)
             : std::nullopt;
}

void CheckInstalledByAndMaybeUpdate(const base::Time& api_call_time,
                                    const GURL& requesting_page,
                                    const webapps::AppId& app_id,
                                    AppLock& lock,
                                    base::DictValue& debug_value) {
  ScopedRegistryUpdate update = lock.sync_bridge().BeginUpdate();
  WebApp* app_to_update = update->UpdateApp(app_id);
  if (!app_to_update) {
    // App was uninstalled before we could update it.
    return;
  }
  app_to_update->AddInstalledByInfo(
      web_app::AppInstalledBy(api_call_time, requesting_page));
}

void EmitInstallResultUma(bool triggered_from_element,
                          web_app::WebInstallServiceResult result) {
  base::UmaHistogramEnumeration(
      triggered_from_element ? kInstallElementResultUma : kInstallApiResultUma,
      result);
  base::UmaHistogramEnumeration(
      base::StrCat({"WebApp.WebInstallService.",
                    triggered_from_element ? "Element" : "Api", ".Result"}),
      result);
}

void EmitInstallTypeUma(bool triggered_from_element,
                        web_app::WebInstallServiceType install_type) {
  base::UmaHistogramEnumeration(
      triggered_from_element ? kInstallElementTypeUma : kInstallApiTypeUma,
      install_type);
  base::UmaHistogramEnumeration(
      base::StrCat({"WebApp.WebInstallService.",
                    triggered_from_element ? "Element" : "Api",
                    ".InstallType"}),
      install_type);
}

}  // namespace

WebInstallServiceImpl::WebInstallServiceImpl(
    content::RenderFrameHost& render_frame_host,
    mojo::PendingReceiver<blink::mojom::WebInstallService> receiver,
    base::SelfDeletingPassKey key)
    : content::DocumentService<blink::mojom::WebInstallService>(
          render_frame_host,
          std::move(receiver),
          key),
      content::WebContentsObserver(
          content::WebContents::FromRenderFrameHost(&render_frame_host)),
      frame_routing_id_(render_frame_host.GetGlobalId()),
      last_committed_url_(render_frame_host.GetLastCommittedURL()) {}

WebInstallServiceImpl::~WebInstallServiceImpl() = default;

void WebInstallServiceImpl::PrimaryPageChanged(content::Page& page) {
  if (initiating_page_ && initiating_page_.get() != &page) {
    initiating_page_changed_during_install_ = true;
    if (manifest_fetcher_) {
      manifest_fetcher_->Cancel();
    }
  }
}

// static
void WebInstallServiceImpl::CreateIfAllowed(
    content::RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<blink::mojom::WebInstallService> receiver) {
  CHECK(render_frame_host);

  CHECK(base::FeatureList::IsEnabled(blink::features::kWebAppInstallation) ||
        base::FeatureList::IsEnabled(blink::features::kInstallElement));

  // This class is created only on the primary main frame.
  if (!render_frame_host->IsInPrimaryMainFrame()) {
    mojo::ReportBadMessage("WebInstall not allowed in subframes");
    return;
  }

  if (!render_frame_host->GetLastCommittedURL().SchemeIsHTTPOrHTTPS()) {
    return;
  }

  // TODO(crbug.com/493534965): Evaluate sandbox restrictions. In the meantime,
  // Web Install API is not available in any sandboxed contexts, including
  // sandboxed top-level documents, as well as frames with sandbox flags
  // (whether from iframe sandbox attribute, CSP sandbox directive, or inherited
  // from window.open() opener).
  if (render_frame_host->IsSandboxed(network::mojom::WebSandboxFlags::kAll)) {
    mojo::ReportBadMessage("WebInstall not allowed in a sandboxed contexts");
    return;
  }

  if (!network::IsOriginPotentiallyTrustworthy(
          render_frame_host->GetLastCommittedOrigin())) {
    return;
  }

  base::MakeSelfDeleting<WebInstallServiceImpl>(*render_frame_host,
                                                std::move(receiver));
}

// static
base::AutoReset<size_t>
WebInstallServiceImpl::SetMaxCrossOriginQueriesForTesting(  // IN-TEST
    size_t max_queries) {
  return base::AutoReset<size_t>(&g_max_cross_origin_queries, max_queries);
}

// static
base::AutoReset<base::TimeDelta>
WebInstallServiceImpl::SetMinCrossOriginQueryIntervalForTesting(  // IN-TEST
    base::TimeDelta interval) {
  return base::AutoReset<base::TimeDelta>(&g_min_cross_origin_query_interval,
                                          interval);
}

void WebInstallServiceImpl::IsInstalled(
    blink::mojom::ManifestInstallOptionsPtr options,
    IsInstalledCallback callback) {
  if (!base::FeatureList::IsEnabled(blink::features::kInstallElement)) {
    ReportBadMessageAndDeleteThis(
        "IsInstalled requires InstallElement feature");
    return;
  }

  if (!render_frame_host().IsActive()) {
    std::move(callback).Run(false);
    return;
  }

  if (IsEmbeddedOrNonDefaultStoragePartition(render_frame_host())) {
    std::move(callback).Run(false);
    return;
  }

  if (!render_frame_host().IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kWebAppInstallation)) {
    ReportBadMessageAndDeleteThis(
        "WebInstall not allowed by Permissions Policy");
    return;
  }

  // TODO(crbug.com/485281836): 10px difference between Install and Launch
  // element states. Once this is addressed, re-evaluate whether manifest_url
  // can/should be used for a fallback lookup.
  if (!options || !options->manifest_id) {
    std::move(callback).Run(false);
    return;
  }

  const GURL& manifest_id_url = *options->manifest_id;
  if (!manifest_id_url.is_valid() || !manifest_id_url.SchemeIsHTTPOrHTTPS()) {
    std::move(callback).Run(false);
    return;
  }

  std::optional<webapps::ManifestId> manifest_id =
      webapps::ManifestId::Create(manifest_id_url);
  if (!manifest_id) {
    std::move(callback).Run(false);
    return;
  }

  const url::Origin document_origin =
      render_frame_host().GetLastCommittedOrigin();

  // Same-origin queries are not rate limited.
  if (document_origin.IsSameOriginWith(url::Origin::Create(manifest_id_url))) {
    RunIsInstalledLookup(std::move(*manifest_id), std::move(callback));
    return;
  }

  // Rate limit queries that could expose cross-origin app installation state.

  // Per-document cap. Counts attempts (not accepts) so that abuse permanently
  // exhausts the budget. Queries are counted when received, not when they're
  // dispatched.
  cross_origin_query_count_++;
  if (cross_origin_query_count_ > g_max_cross_origin_queries) {
    std::move(callback).Run(false);
    return;
  }

  // Compute how long to defer this query. Each cross-origin query is
  // dispatched at its own reserved slot, with slots spaced by
  // `g_min_cross_origin_query_interval`.
  // `next_cross_origin_query_dispatch_time_` tracks the next available slot.
  // This query takes that slot, then advances it for the next query.
  base::TimeTicks now = base::TimeTicks::Now();
  base::TimeDelta delay =
      std::max(base::TimeDelta(), next_cross_origin_query_dispatch_time_ - now);

  // Calculate the next slot. `max(now, ...)` re-bases at `now` to account for
  // queries received after an extended idle period.
  next_cross_origin_query_dispatch_time_ =
      std::max(now, next_cross_origin_query_dispatch_time_) +
      g_min_cross_origin_query_interval;

  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&WebInstallServiceImpl::RunIsInstalledLookup,
                     weak_ptr_factory_.GetWeakPtr(), std::move(*manifest_id),
                     std::move(callback)),
      delay);
}

void WebInstallServiceImpl::RunIsInstalledLookup(
    webapps::ManifestId manifest_id,
    IsInstalledCallback callback) {
  auto* provider = WebAppProvider::GetForWebApps(
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext()));
  // The feature is guaranteed to be enabled at this point, but the provider may
  // be null, for example in Incognito.
  if (!provider) {
    std::move(callback).Run(false);
    return;
  }

  std::move(callback).Run(
      FindInstalledAppByManifestId(*provider, manifest_id).has_value());
}

void WebInstallServiceImpl::InstallFromManifest(
    blink::mojom::ManifestInstallOptionsPtr options,
    InstallFromManifestCallback callback) {
  if (!base::FeatureList::IsEnabled(blink::features::kWebAppInstallation)) {
    ReportBadMessageAndDeleteThis(
        "InstallFromManifest requires WebAppInstallation feature");
    return;
  }

  StartInstallRequest(std::move(options), std::move(callback),
                      /*triggered_from_element=*/false);
}

void WebInstallServiceImpl::ElementInstallFromManifest(
    blink::mojom::ManifestInstallOptionsPtr options,
    InstallFromManifestCallback callback) {
  if (!base::FeatureList::IsEnabled(blink::features::kInstallElement)) {
    ReportBadMessageAndDeleteThis(
        "ElementInstallFromManifest requires InstallElement feature");
    return;
  }

  StartInstallRequest(std::move(options), std::move(callback),
                      /*triggered_from_element=*/true);
}

void WebInstallServiceImpl::StartInstallRequest(
    blink::mojom::ManifestInstallOptionsPtr options,
    InstallFromManifestCallback callback,
    bool triggered_from_element) {
  const WebInstallServiceType install_type =
      options ? WebInstallServiceType::kBackgroundDocument
              : WebInstallServiceType::kCurrentDocument;
  base::expected<void, InstallValidationError> validation_result =
      ValidateInstallRequest();
  if (!validation_result.has_value()) {
    switch (validation_result.error()) {
      case InstallValidationError::kFrameInactive:
      case InstallValidationError::kUnsupportedContext:
        EmitInstallResultUma(
            triggered_from_element,
            web_app::WebInstallServiceResult::kUnexpectedFailure);
        std::move(callback).Run(
            blink::mojom::WebInstallServiceResult::kAbortError);
        return;
      case InstallValidationError::kPermissionsPolicyDisallowed:
        ReportBadMessageAndDeleteThis(
            "WebInstall not allowed by Permissions Policy");
        return;
      case InstallValidationError::kInstallInProgress:
        EmitInstallTypeUma(triggered_from_element, install_type);
        EmitInstallResultUma(
            triggered_from_element,
            web_app::WebInstallServiceResult::kInstallInProgress);
        if (install_type == WebInstallServiceType::kBackgroundDocument) {
          // Emit the requesting-page UKM for abuse-monitoring coverage:
          // repeated in-progress rejections attribute back to the calling page.
          ukm::SourceId requesting_page_source_id =
              render_frame_host().GetPageUkmSourceId();
          if (requesting_page_source_id != ukm::kInvalidSourceId) {
            auto builder =
                ukm::builders::WebApp_WebInstall(requesting_page_source_id);
            if (triggered_from_element) {
              builder.SetElementResultByRequestingPage(static_cast<int>(
                  web_app::WebInstallServiceResult::kInstallInProgress));
            } else {
              builder.SetResultByRequestingPage(static_cast<int>(
                  web_app::WebInstallServiceResult::kInstallInProgress));
            }
            builder.Record(ukm::UkmRecorder::Get());
          }
        }
        std::move(callback).Run(
            blink::mojom::WebInstallServiceResult::kAbortError);
        return;
      case InstallValidationError::kMissingUserActivation:
        EmitInstallResultUma(
            triggered_from_element,
            web_app::WebInstallServiceResult::kMissingUserActivation);
        std::move(callback).Run(
            blink::mojom::WebInstallServiceResult::kMissingActivationError);
        return;
      case InstallValidationError::kPermissionDenied:
        EmitInstallResultUma(
            triggered_from_element,
            web_app::WebInstallServiceResult::kPermissionDenied);
        std::move(callback).Run(
            blink::mojom::WebInstallServiceResult::kAbortError);
        return;
    }
    NOTREACHED();
  }

  if (options) {
    InstallFromManifestInternal(std::move(options), std::move(callback),
                                triggered_from_element);
  } else {
    InstallCurrentDocumentInternal(std::move(callback), triggered_from_element);
  }
}

base::expected<void, WebInstallServiceImpl::InstallValidationError>
WebInstallServiceImpl::ValidateInstallRequest() {
  if (!render_frame_host().IsActive()) {
    return base::unexpected(InstallValidationError::kFrameInactive);
  }

  if (IsEmbeddedOrNonDefaultStoragePartition(render_frame_host())) {
    return base::unexpected(InstallValidationError::kUnsupportedContext);
  }

  if (!render_frame_host().IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kWebAppInstallation)) {
    return base::unexpected(
        InstallValidationError::kPermissionsPolicyDisallowed);
  }

  // Check concurrent install state before consuming transient user activation
  // so overlapping requests reject with `kInstallInProgress` without depleting
  // activation, and preserve `WebInstallServiceType`/UKM attribution.
  if (IsInstallInProgress()) {
    return base::unexpected(InstallValidationError::kInstallInProgress);
  }

  // `NavigatorWebInstall` consumes transient user activation locally in the
  // renderer (`UserActivationUpdateScope::kCurrentRenderer`), and `<install>`
  // relies on trusted activation events, so this browser-side check is the
  // authoritative security gate and frame-tree consumption point.
  if (!render_frame_host().ConsumeTransientUserActivation()) {
    return base::unexpected(InstallValidationError::kMissingUserActivation);
  }

  if (content::PermissionController* permission_controller =
          render_frame_host().GetBrowserContext()->GetPermissionController()) {
    content::PermissionResult permission_result =
        permission_controller->GetPermissionResultForCurrentDocument(
            content::PermissionDescriptorUtil::
                CreatePermissionDescriptorForPermissionType(
                    blink::PermissionType::WEB_APP_INSTALLATION),
            &render_frame_host());
    // Background `navigator.install()` still enforces soft denials later in
    // `RequestWebInstallPermission()`, whereas `<install>` and
    // current-document installs only block on non-ignorable sources.
    if (permission_result.status == PermissionStatus::DENIED &&
        !permissions::PermissionUtil::CanCapabilityElementsIgnoreSource(
            permission_result.source)) {
      return base::unexpected(InstallValidationError::kPermissionDenied);
    }
  }

  return base::ok();
}

void WebInstallServiceImpl::InstallFromManifestInternal(
    blink::mojom::ManifestInstallOptionsPtr options,
    InstallFromManifestCallback callback,
    bool triggered_from_element) {
  CHECK(!IsInstallInProgress());

  // The manifest URL flow always installs a background document (a remote
  // manifest), never the current document.
  EmitInstallTypeUma(triggered_from_element,
                     web_app::WebInstallServiceType::kBackgroundDocument);

  base::ScopedClosureRunner install_guard = ReserveInstallInProgress();

  // Available regardless of fetch/parse, so it is recorded on every exit path.
  ukm::SourceId requesting_page_source_id =
      render_frame_host().GetPageUkmSourceId();

  // Origin used to key the installed-app UKM. Set only when the manifest URL
  // is HTTPS; the actual APP_ID source is allocated lazily inside
  // `callback_with_metrics` so that no source is created if this callback
  // never runs (e.g. tab/browser closes mid-install).
  std::optional<url::Origin> installed_app_origin;
  if (options->manifest_url.SchemeIs(url::kHttpsScheme)) {
    installed_app_origin = url::Origin::Create(options->manifest_url);
  }

  // Wrap the blink callback in another that records result UMA/UKMs and
  // releases the install guard before running the blink callback.
  auto callback_with_metrics = base::BindOnce(
      [](InstallFromManifestCallback callback,
         base::ScopedClosureRunner install_guard, bool triggered_from_element,
         ukm::SourceId requesting_page_source_id,
         std::optional<url::Origin> installed_app_origin,
         web_app::WebInstallServiceResult metrics_result,
         blink::mojom::WebInstallServiceResult result) {
        EmitInstallResultUma(triggered_from_element, metrics_result);

        // The requesting-page and installed-app UKMs are recorded
        // independently: the requesting-page UKM keys on the calling page's
        // NAVIGATION_ID and can be missing if the page has no source id.
        if (requesting_page_source_id != ukm::kInvalidSourceId) {
          auto requesting_page_builder =
              ukm::builders::WebApp_WebInstall(requesting_page_source_id);
          if (triggered_from_element) {
            requesting_page_builder.SetElementResultByRequestingPage(
                static_cast<int>(metrics_result));
          } else {
            requesting_page_builder.SetResultByRequestingPage(
                static_cast<int>(metrics_result));
          }
          requesting_page_builder.Record(ukm::UkmRecorder::Get());
        }

        if (installed_app_origin.has_value()) {
          // Allocate the APP_ID source lazily here (rather than up front) so
          // no source is created when this callback never runs. Delete the
          // source right after recording so it does not linger in the APP_ID
          // quota, since APP_ID sources are not automatically purged.
          ukm::SourceId installed_app_source_id =
              ukm::AppSourceUrlRecorder::GetSourceIdForPWA(
                  installed_app_origin->GetURL());
          CHECK(ukm::GetSourceIdType(installed_app_source_id) ==
                ukm::SourceIdType::APP_ID);
          auto installed_app_builder =
              ukm::builders::WebApp_WebInstall(installed_app_source_id);
          if (triggered_from_element) {
            installed_app_builder.SetElementResultByInstalledApp(
                static_cast<int>(metrics_result));
          } else {
            installed_app_builder.SetResultByInstalledApp(
                static_cast<int>(metrics_result));
          }
          installed_app_builder.Record(ukm::UkmRecorder::Get());
          ukm::AppSourceUrlRecorder::MarkSourceForDeletion(
              installed_app_source_id);
        }

        // `install_guard` releases the guard when it goes out of scope.
        std::move(callback).Run(result);
      },
      std::move(callback), std::move(install_guard), triggered_from_element,
      requesting_page_source_id, std::move(installed_app_origin));

  const GURL install_target = options->manifest_url;

  // Exclude file://, chrome://, data:, blob:, etc.
  if (!IsUrlAllowedForWebInstall(install_target)) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kUnexpectedFailure,
             blink::mojom::WebInstallServiceResult::kDataError);
    return;
  }

  // DevTools Inspector Issues expose manifest failures only when the provided
  // manifest URL is same-origin with the initiating document. Snapshot this
  // decision before async work so later navigations or redirects cannot
  // change it.
  const bool can_report_devtools_issue =
      render_frame_host().GetLastCommittedOrigin().IsSameOriginWith(
          url::Origin::Create(install_target));

  // Reject early if another install is already active on this web contents.
  // This avoids unnecessary network fetches and protects against showing
  // multiple install dialogs.
  auto* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host());

  // Null in two cases: `AreWebAppsUserInstallable` is false (e.g.
  // Incognito/OTR), OR `TabFeatures` was never initialized for this
  // WebContents.
  webapps::MLInstallabilityPromoter* promoter =
      webapps::MLInstallabilityPromoter::FromWebContents(web_contents);
  if (promoter && promoter->HasCurrentInstall()) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kInstallInProgress,
             blink::mojom::WebInstallServiceResult::kAbortError);
    return;
  }

  auto* initiating_profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());

  // Use the original profile to access the command system.
  auto* provider =
      WebAppProvider::GetForWebApps(initiating_profile->GetOriginalProfile());
  // Check the actual web contents; may be Incognito/OTR, in which case
  // `IsInstallingForWebContents` will always be false.
  if (provider &&
      provider->command_manager().IsInstallingForWebContents(web_contents)) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kInstallInProgress,
             blink::mojom::WebInstallServiceResult::kAbortError);
    return;
  }

  if (!content::FrameConnectionAllowlistAllowsRequestAndReportIfNeeded(
          &render_frame_host(), install_target, /*is_redirect=*/false)) {
    if (can_report_devtools_issue) {
      ReportWebInstallIssue(
          render_frame_host(), install_target,
          blink::mojom::WebInstallIssueReason::kManifestNetworkError);
    }
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kInstallCommandFailed,
             blink::mojom::WebInstallServiceResult::kDataError);
    return;
  }

  // The concurrent install guard checks have passed; register this install
  // on the web contents. `promoter` and `tracker` may be null (Incognito/OTR).
  std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker;
  if (promoter) {
    install_tracker = promoter->RegisterCurrentInstallForWebContents(
        webapps::WebappInstallSource::WEB_INSTALL);
  }

  const net::IsolationInfo subresource_info =
      render_frame_host().GetIsolationInfoForSubresources();
  CHECK(!subresource_info.IsEmpty());
  // Preserve the frame's partition key (origins, nonce, partition) while
  // clearing SiteForCookies for this credentialless manifest fetch.
  const net::IsolationInfo isolation_info = net::IsolationInfo::Create(
      subresource_info.request_type(), *subresource_info.top_frame_origin(),
      *subresource_info.frame_origin(), net::SiteForCookies(),
      subresource_info.nonce(), subresource_info.GetNetworkIsolationPartition(),
      subresource_info.frame_ancestor_relation());

  network::mojom::ClientSecurityStatePtr client_security_state =
      render_frame_host().BuildClientSecurityState();
  CHECK(client_security_state);
  // The manifest never enters the initiating renderer (it is parsed in an
  // isolated `about:blank` BrowsingInstance), so clear COEP and DIP to prevent
  // future CORP checks in `URLLoader` from breaking cross-origin installs.
  client_security_state->cross_origin_embedder_policy =
      network::CrossOriginEmbedderPolicy();
  client_security_state->document_isolation_policy =
      network::DocumentIsolationPolicy();

  CHECK(!IsEmbeddedOrNonDefaultStoragePartition(render_frame_host()));

  // Fetch the manifest even in Incognito/off-the-record profiles so that
  // DataErrors (invalid JSON, missing id) are returned accurately. This
  // prevents sites from using error differences to detect Incognito mode.
  manifest_fetcher_ = std::make_unique<WebInstallManifestFetcher>(
      install_target, initiating_profile->GetURLLoaderFactory(),
      render_frame_host().GetLastCommittedOrigin(), isolation_info,
      std::move(client_security_state),
      base::BindRepeating(
          &WebInstallServiceImpl::CreateURLLoaderNetworkObserver,
          base::Unretained(this)));

  manifest_fetcher_->Fetch(base::BindOnce(
      &WebInstallServiceImpl::OnManifestFetched, weak_ptr_factory_.GetWeakPtr(),
      std::move(callback_with_metrics), std::move(options),
      std::move(install_tracker), triggered_from_element,
      can_report_devtools_issue));
}

void WebInstallServiceImpl::InstallCurrentDocumentInternal(
    InstallFromManifestCallback callback,
    bool triggered_from_element) {
  CHECK(!IsInstallInProgress());

  EmitInstallTypeUma(triggered_from_element,
                     web_app::WebInstallServiceType::kCurrentDocument);

  base::ScopedClosureRunner install_guard = ReserveInstallInProgress();

  initiating_page_ = render_frame_host().GetPage().GetWeakPtr();
  initiating_page_changed_during_install_ = false;

  // Wrap the callback to record metrics and release the install guard on every
  // exit path.
  auto callback_with_metrics = base::BindOnce(
      [](InstallFromManifestCallback callback,
         base::ScopedClosureRunner install_guard, bool triggered_from_element,
         web_app::WebInstallServiceResult metrics_result,
         blink::mojom::WebInstallServiceResult install_result) {
        // Current document installs fire UMAs only, no UKMs.
        EmitInstallResultUma(triggered_from_element, metrics_result);
        std::move(callback).Run(install_result);
      },
      std::move(callback), std::move(install_guard), triggered_from_element);

  auto* rfh = content::RenderFrameHost::FromID(frame_routing_id_);
  if (!rfh) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kUnexpectedFailure,
             blink::mojom::WebInstallServiceResult::kAbortError);
    return;
  }

  // Exclude file://, chrome://, data:, blob:, etc.
  if (!IsUrlAllowedForWebInstall(last_committed_url_)) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kInstallCommandFailed,
             blink::mojom::WebInstallServiceResult::kDataError);
    return;
  }

  // Reject early if another install is already active on this web contents.
  // Note - do not register *this* install yet, as we need to handle OTR
  // contexts first.
  auto* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host());
  // Null if `AreWebAppsUserInstallable` is false (e.g. Incognito/OTR), or
  // `TabFeatures` was not initialized for `web_contents`.
  webapps::MLInstallabilityPromoter* promoter =
      webapps::MLInstallabilityPromoter::FromWebContents(web_contents);
  if (promoter && promoter->HasCurrentInstall()) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kInstallInProgress,
             blink::mojom::WebInstallServiceResult::kAbortError);
    return;
  }

  // At this point, `profile` can still be Incognito/OTR. Validate the current
  // document's installability before checking profile support so we can still
  // report data errors in OTR profiles.
  auto* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  Profile* provider_profile =
      AreWebAppsEnabled(profile) ? profile : profile->GetOriginalProfile();

  auto* provider = WebAppProvider::GetForWebApps(provider_profile);
  if (!provider) {
    // Null for some System, kiosk, or unusual embedder-created profiles.
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kUnexpectedFailure,
             blink::mojom::WebInstallServiceResult::kAbortError);
    return;
  }

  // Create a new data retriever for this call. The retriever is stored in
  // `data_retrievers_` so it gets destroyed when this service is destroyed,
  // or when the callback completes.
  std::unique_ptr<WebAppDataRetriever> data_retriever =
      provider->web_contents_manager().CreateDataRetriever();
  base::WeakPtr<WebAppDataRetriever> weak_data_retriever =
      data_retriever->GetWeakPtr();

  data_retrievers_.insert(std::move(data_retriever));
  webapps::InstallableParams params;
  // `false` so Incognito/OTR profiles do not fail before developer-provided
  // manifest data is validated.
  params.check_eligibility = false;
  params.valid_primary_icon = true;
  params.installable_criteria =
      webapps::InstallableCriteria::kValidManifestIgnoreDisplay;
  // Use the URL declared by the document for Issue eligibility and display so
  // a redirect does not expose its destination URL.
  const std::optional<GURL> linked_manifest_url =
      initiating_page_->GetManifestUrl();
  weak_data_retriever->CheckInstallabilityAndRetrieveManifest(
      web_contents,
      base::BindOnce(&WebInstallServiceImpl::
                         OnDidCheckInstallabilityForCurrentDocumentInstall,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(callback_with_metrics), weak_data_retriever,
                     linked_manifest_url),
      params);
  return;
}

void WebInstallServiceImpl::OnDidCheckInstallabilityForCurrentDocumentInstall(
    InstallFromManifestCallbackWithMetrics callback_with_metrics,
    base::WeakPtr<WebAppDataRetriever> data_retriever,
    std::optional<GURL> linked_manifest_url,
    std::optional<blink::Manifest> manifest,
    bool valid_manifest_for_web_app,
    webapps::InstallableStatusCode error_code,
    std::optional<blink::mojom::ManifestRequestResult>
        manifest_request_result) {
  // Remove the data retriever from the set now that the callback has completed.
  if (data_retriever) {
    data_retrievers_.erase(data_retriever.get());
  }

  // Return DataError if no manifest was retrieved or it failed the requested
  // installability checks.
  if (!manifest || !valid_manifest_for_web_app ||
      error_code != webapps::InstallableStatusCode::NO_ERROR_DETECTED) {
    const bool can_report_for_initiating_page =
        !IsInitiatingPageGoneOrChanged();
    const bool has_no_linked_manifest =
        !linked_manifest_url || linked_manifest_url->is_empty();
    if (can_report_for_initiating_page &&
        error_code == webapps::InstallableStatusCode::NO_MANIFEST &&
        has_no_linked_manifest) {
      // There is no manifest resource to associate with this Issue.
      ReportWebInstallIssue(render_frame_host(), std::nullopt,
                            blink::mojom::WebInstallIssueReason::kNoManifest);
    } else if (can_report_for_initiating_page && linked_manifest_url &&
               linked_manifest_url->is_valid() &&
               origin().IsSameOriginWith(
                   url::Origin::Create(*linked_manifest_url))) {
      // Linked-manifest failures are reported only for same-origin resources
      // with a corresponding public Issue reason.
      if (auto reason = GetIssueReasonForInstallabilityError(
              error_code, manifest_request_result)) {
        ReportWebInstallIssue(render_frame_host(), linked_manifest_url,
                              *reason);
      }
    }
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kInstallCommandFailed,
             blink::mojom::WebInstallServiceResult::kDataError);
    return;
  }

  // The Web Install API currently requires that the manifest is from the same
  // trusted origin as the current document to prevent origin spoofing.
  if (!origin().IsSameOriginWith(manifest->id())) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kInstallCommandFailed,
             blink::mojom::WebInstallServiceResult::kDataError);
    return;
  }

  // The Web Install API no-argument signature requires the manifest to have a
  // developer-specified id to prevent multiple installs of the same app.
  if (!manifest->has_custom_id()) {
    if (!IsInitiatingPageGoneOrChanged() && linked_manifest_url &&
        linked_manifest_url->is_valid() &&
        origin().IsSameOriginWith(url::Origin::Create(*linked_manifest_url))) {
      ReportWebInstallIssue(
          render_frame_host(), linked_manifest_url,
          blink::mojom::WebInstallIssueReason::kManifestMissingId);
    }
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kNoCustomManifestId,
             blink::mojom::WebInstallServiceResult::kDataError);
    return;
  }

  // The initiating page changed during manifest check - this intentionally
  // comes after the id checks above to preserve DataError behavior.
  if (IsInitiatingPageGoneOrChanged()) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kUnexpectedFailure,
             blink::mojom::WebInstallServiceResult::kAbortError);
    return;
  }

  // Manifest was successfully parsed and meets all web install requirements.
  // Check if web app installs are supported in this profile (fails for
  // Incognito/Guest). This check intentionally comes after manifest parse so
  // that DataErrors surface identically regardless of profile type.
  // Now that we've surfaced all profile-identifying data errors, abort if
  // `profile` is OTR.
  auto* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  if (!AreWebAppsUserInstallable(profile)) {
    WebAppUiManager::TriggerInstallNotSupportedDialog(
        content::WebContents::FromRenderFrameHost(&render_frame_host()),
        profile,
        base::BindOnce(
            &WebInstallServiceImpl::OnManifestInstallNotSupportedDialogClosed,
            weak_ptr_factory_.GetWeakPtr(), std::move(callback_with_metrics)));
    return;
  }

  // Continue with the installation process. First check if the current document
  // is already installed.
  auto* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host());
  auto* provider = WebAppProvider::GetForWebContents(web_contents);
  CHECK(provider);
  std::optional<webapps::ManifestId> computed_manifest_id =
      webapps::ManifestId::Create(manifest->id());
  CHECK(computed_manifest_id);

  std::optional<webapps::AppId> installed_app_id =
      FindInstalledAppByManifestId(*provider, *computed_manifest_id);
  if (installed_app_id) {
    web_app::WebAppTabHelper* tab_helper =
        web_app::WebAppTabHelper::FromWebContents(web_contents);
    // We're already in the installed app window. No need to launch anything.
    if (tab_helper->window_app_id() == *installed_app_id) {
      OnAppInstalledFromManifest(
          std::move(callback_with_metrics), *installed_app_id,
          webapps::InstallResultCode::kSuccessAlreadyInstalled);
      return;
    }

    // Acquire a lock on `installed_app_id` and initiate launch dialog.
    provider->scheduler().ScheduleCallback<AppLock>(
        "WebInstallServiceImpl::"
        "OnDidCheckInstallabilityForCurrentDocumentInstall",
        AppLockDescription(*installed_app_id),
        base::BindOnce(&WebInstallServiceImpl::RecheckInstalledAppMaybeLaunch,
                       weak_ptr_factory_.GetWeakPtr(),
                       std::move(callback_with_metrics),
                       webapps::AppId(*installed_app_id), web_contents),
        /*on_complete=*/base::DoNothing());
    return;
  }

  // The current document is NOT associated with an installed app. Proceed with
  // install.
  provider->ui_manager().TriggerInstallDialog(
      content::WebContents::FromRenderFrameHost(&render_frame_host()),
      webapps::WebappInstallSource::WEB_INSTALL,
      base::BindOnce(&WebInstallServiceImpl::OnAppInstalledFromManifest,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(callback_with_metrics)));
}

void WebInstallServiceImpl::RecheckInstalledAppMaybeLaunch(
    InstallFromManifestCallbackWithMetrics callback_with_metrics,
    webapps::AppId installed_app_id,
    content::WebContents* web_contents,
    AppLock& lock,
    base::DictValue& debug_value) {
  // Now that we've locked the app, re-confirm the current document is still
  // already installed on the current device.
  if (!lock.registrar().AppMatches(
          installed_app_id,
          web_app::WebAppFilter::LaunchableFromInstallApi())) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kUnexpectedFailure,
             blink::mojom::WebInstallServiceResult::kAbortError);
    return;
  }

  auto* provider = WebAppProvider::GetForWebContents(web_contents);
  CHECK(provider);

  if (IsInitiatingPageGoneOrChanged()) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kUnexpectedFailure,
             blink::mojom::WebInstallServiceResult::kAbortError);
    return;
  }

  // Now that we know the app is already installed, show the intent picker
  // scoped to the resolved app so nested-scope URLs don't reintroduce ambiguity
  // between the parent and child apps that both control the current document.
  provider->ui_manager().ShowIntentPicker(
      web_contents->GetURL(), web_contents,
      base::BindOnce(&WebInstallServiceImpl::OnIntentPickerMaybeLaunched,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(callback_with_metrics), installed_app_id),
      installed_app_id);
}

void WebInstallServiceImpl::OnIntentPickerMaybeLaunched(
    InstallFromManifestCallbackWithMetrics callback_with_metrics,
    webapps::AppId app_id,
    bool user_chose_to_open) {
  // If the user chose to open the app in the intent picker and the page is
  // still live, return success. Otherwise, return an abort error.
  if (user_chose_to_open && !IsInitiatingPageGoneOrChanged()) {
    OnAppInstalledFromManifest(
        std::move(callback_with_metrics), app_id,
        webapps::InstallResultCode::kSuccessAlreadyInstalled);
  } else {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kSuccessAlreadyInstalled,
             blink::mojom::WebInstallServiceResult::kAbortError);
  }
}

void WebInstallServiceImpl::OnManifestFetched(
    InstallFromManifestCallbackWithMetrics callback_with_metrics,
    blink::mojom::ManifestInstallOptionsPtr options,
    std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
    bool triggered_from_element,
    bool can_report_devtools_issue,
    base::expected<std::string, WebInstallManifestFetchError> result) {
  manifest_fetcher_.reset();

  if (!result.has_value()) {
    if (IsInitiatingPageGoneOrChanged()) {
      std::move(callback_with_metrics)
          .Run(web_app::WebInstallServiceResult::kUnexpectedFailure,
               blink::mojom::WebInstallServiceResult::kAbortError);
      return;
    }
    if (can_report_devtools_issue) {
      if (auto issue_reason = GetIssueReasonForFetchError(result.error())) {
        ReportWebInstallIssue(render_frame_host(), options->manifest_url,
                              *issue_reason);
      }
    }
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kInstallCommandFailed,
             blink::mojom::WebInstallServiceResult::kDataError);
    return;
  }

  // Select the profile where web apps are enabled to access the command system
  // for parsing. The provider lives on the original profile for desktop
  // Incognito, but on the off-the-record profile for ChromeOS guest sessions.
  auto* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  Profile* provider_profile =
      AreWebAppsEnabled(profile) ? profile : profile->GetOriginalProfile();
  auto* provider = WebAppProvider::GetForWebApps(provider_profile);
  if (!provider) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kUnexpectedFailure,
             blink::mojom::WebInstallServiceResult::kAbortError);
    return;
  }

  const GURL manifest_url = options->manifest_url;
  provider->command_manager().ScheduleCommand(
      std::make_unique<ParseManifestFromManifestUrlCommand>(
          manifest_url, std::move(*result),
          base::BindOnce(&WebInstallServiceImpl::OnManifestParsed,
                         weak_ptr_factory_.GetWeakPtr(),
                         std::move(callback_with_metrics), std::move(options),
                         std::move(install_tracker), triggered_from_element,
                         can_report_devtools_issue)));
}

void WebInstallServiceImpl::OnManifestParsed(
    InstallFromManifestCallbackWithMetrics callback_with_metrics,
    blink::mojom::ManifestInstallOptionsPtr options,
    std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
    bool triggered_from_element,
    bool can_report_devtools_issue,
    ParseManifestResult parse_result) {
  if (!parse_result.has_value()) {
    std::optional<blink::mojom::WebInstallIssueReason> issue_reason =
        GetIssueReasonForParseError(parse_result.error());
    if (can_report_devtools_issue && issue_reason.has_value() &&
        !IsInitiatingPageGoneOrChanged()) {
      ReportWebInstallIssue(render_frame_host(), options->manifest_url,
                            *issue_reason);
    }
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kInstallCommandFailed,
             blink::mojom::WebInstallServiceResult::kDataError);
    return;
  }
  blink::Manifest parsed_manifest = std::move(parse_result).value();

  // If the developer provided a manifest ID, it should match what was just
  // parsed and computed.
  if (options->manifest_id.has_value()) {
    if (parsed_manifest.id() != *options->manifest_id) {
      std::move(callback_with_metrics)
          .Run(web_app::WebInstallServiceResult::kManifestIdMismatch,
               blink::mojom::WebInstallServiceResult::kDataError);
      return;
    }
  } else {
    // The developer did not provide a manifest ID, so the parsed manifest
    // must have declared one.
    if (!parsed_manifest.has_custom_id()) {
      if (can_report_devtools_issue && !IsInitiatingPageGoneOrChanged()) {
        ReportWebInstallIssue(
            render_frame_host(), options->manifest_url,
            blink::mojom::WebInstallIssueReason::kManifestMissingId);
      }
      std::move(callback_with_metrics)
          .Run(web_app::WebInstallServiceResult::kNoCustomManifestId,
               blink::mojom::WebInstallServiceResult::kDataError);
      return;
    }
  }

  // Explicit manifest installs require at least one parsed icon. Check before
  // profile and permission checks to preserve DataError behavior.
  if (parsed_manifest.icons().empty()) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kNoManifestIcons,
             blink::mojom::WebInstallServiceResult::kDataError);
    return;
  }

  // The initiating page changed during parsing - this intentionally comes
  // after the id checks above to preserve DataError behavior.
  if (IsInitiatingPageGoneOrChanged()) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kUnexpectedFailure,
             blink::mojom::WebInstallServiceResult::kAbortError);
    return;
  }

  // Manifest was successfully parsed and meets all web install requirements.
  // Check if web app installs are supported in this profile (fails for
  // Incognito/Guest). This check intentionally comes after fetch+parse so that
  // DataErrors surface identically regardless of profile type.
  auto* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  if (!AreWebAppsUserInstallable(profile)) {
    WebAppUiManager::TriggerInstallNotSupportedDialog(
        content::WebContents::FromRenderFrameHost(&render_frame_host()),
        profile,
        base::BindOnce(
            &WebInstallServiceImpl::OnManifestInstallNotSupportedDialogClosed,
            weak_ptr_factory_.GetWeakPtr(), std::move(callback_with_metrics)));
    return;
  }

  // Skip requesting the user permission prompt when install is triggered from
  // the <install> element. The element handles user consent via its own UI
  // (trusted user gesture on the element itself).
  if (triggered_from_element) {
    ContinueManifestInstall(std::move(callback_with_metrics),
                            std::move(options), std::move(install_tracker),
                            std::move(parsed_manifest));
    return;
  }

  RequestWebInstallPermission(
      base::BindOnce(&WebInstallServiceImpl::OnManifestPermissionDecided,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(callback_with_metrics), std::move(options),
                     std::move(install_tracker), std::move(parsed_manifest)));
}

void WebInstallServiceImpl::OnManifestInstallNotSupportedDialogClosed(
    InstallFromManifestCallbackWithMetrics callback_with_metrics) {
  // This dialog is informational only; No "accepted" value is needed, closure
  // always results in an abort error.
  std::move(callback_with_metrics)
      .Run(web_app::WebInstallServiceResult::kUnsupportedProfile,
           blink::mojom::WebInstallServiceResult::kAbortError);
}

void WebInstallServiceImpl::OnManifestPermissionDecided(
    InstallFromManifestCallbackWithMetrics callback_with_metrics,
    blink::mojom::ManifestInstallOptionsPtr options,
    std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
    blink::Manifest manifest,
    const std::vector<content::PermissionResult>& permission_result) {
  CHECK(options);
  CHECK_EQ(permission_result.size(), 1u);

  if (permission_result[0].status != PermissionStatus::GRANTED) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kPermissionDenied,
             blink::mojom::WebInstallServiceResult::kAbortError);
    return;
  }

  ContinueManifestInstall(std::move(callback_with_metrics), std::move(options),
                          std::move(install_tracker), std::move(manifest));
}

void WebInstallServiceImpl::ContinueManifestInstall(
    InstallFromManifestCallbackWithMetrics callback_with_metrics,
    blink::mojom::ManifestInstallOptionsPtr options,
    std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
    blink::Manifest manifest) {
  CHECK(options);

  if (IsInitiatingPageGoneOrChanged()) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kUnexpectedFailure,
             blink::mojom::WebInstallServiceResult::kAbortError);
    return;
  }

  // At this point, `AreWebAppsUserInstallable` is guaranteed true (false case
  // falls out in `OnManifestParsed`), but `install_tracker` may still be null
  // if `TabFeatures` was never initialized for this WebContents (e.g.
  // background/offscreen WebContents, certain test-created WebContents,
  // non browser embedder-owned WebContents, etc.). These WebContents are not
  // expected to call the Web Install API, but must still be handled gracefully.
  if (!install_tracker) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kUnexpectedFailure,
             blink::mojom::WebInstallServiceResult::kAbortError);
    return;
  }

  auto* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  auto* provider = WebAppProvider::GetForWebApps(profile);
  CHECK(provider);

  // If the app described by this manifest is already installed, show a launch
  // dialog, instead of install.
  std::optional<webapps::ManifestId> valid_manifest_id =
      webapps::ManifestId::Create(manifest.id());
  // A successfully parsed manifest always has a valid computed ID.
  CHECK(valid_manifest_id);
  // These reads can be unsafe as the launch command itself rechecks the app
  // state under a lock, and gracefully aborts if it was uninstalled.
  std::optional<webapps::AppId> installed_app_id =
      FindInstalledAppByManifestId(*provider, *valid_manifest_id);
  if (installed_app_id) {
    std::u16string app_title = base::UTF8ToUTF16(
        provider->registrar_unsafe().GetAppShortName(*installed_app_id));

    // Read the installed app's trusted icon from disk. The blocking read picks
    // the maskable icon over `any` on Mac/CrOS and reports the chosen purpose.
    auto icon_read_callback = base::BindOnce(
        &WebInstallServiceImpl::OnManifestLaunchIconRead,
        weak_ptr_factory_.GetWeakPtr(), std::move(callback_with_metrics),
        *installed_app_id, std::move(app_title), std::move(install_tracker));
    provider->icon_manager().ReadTrustedIconsWithFallbackToManifestIcons(
        *installed_app_id, {kIconSizeForLaunchDialog}, IconPurpose::ANY,
        std::move(icon_read_callback));
    return;
  }

  provider->ui_manager().TriggerInstallDialogForManifestInstall(
      content::WebContents::FromRenderFrameHost(&render_frame_host()),
      initiating_page_, std::move(install_tracker), manifest,
      options->manifest_url, last_committed_url_,
      base::BindOnce(&WebInstallServiceImpl::OnAppInstalledFromManifest,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(callback_with_metrics)));
}

void WebInstallServiceImpl::OnAppInstalledFromManifest(
    InstallFromManifestCallbackWithMetrics callback_with_metrics,
    const webapps::AppId& app_id,
    webapps::InstallResultCode code) {
  blink::mojom::WebInstallServiceResult install_result;
  web_app::WebInstallServiceResult uma_result =
      web_app::WebInstallServiceResult::kUnexpectedFailure;

  if (webapps::IsSuccess(code)) {
    install_result = blink::mojom::WebInstallServiceResult::kSuccess;

    if (webapps::IsNewInstall(code)) {
      uma_result = web_app::WebInstallServiceResult::kSuccess;
    } else if (code == webapps::InstallResultCode::kSuccessAlreadyInstalled) {
      uma_result = web_app::WebInstallServiceResult::kSuccessAlreadyInstalled;
    }
  } else {
    switch (code) {
      case webapps::InstallResultCode::kNoCustomManifestId:
        install_result = blink::mojom::WebInstallServiceResult::kDataError;
        uma_result = web_app::WebInstallServiceResult::kNoCustomManifestId;
        break;
      case webapps::InstallResultCode::kManifestIdMismatch:
        install_result = blink::mojom::WebInstallServiceResult::kDataError;
        uma_result = web_app::WebInstallServiceResult::kManifestIdMismatch;
        break;
      case webapps::InstallResultCode::kNoValidIconsInManifest:
        install_result = blink::mojom::WebInstallServiceResult::kDataError;
        uma_result = web_app::WebInstallServiceResult::kNoManifestIcons;
        break;
      // TODO(crbug.com/534847491): Distinguish AbortErrors caused by user
      // cancellation.
      case webapps::InstallResultCode::kUserInstallDeclined:
        install_result = blink::mojom::WebInstallServiceResult::kAbortError;
        uma_result = web_app::WebInstallServiceResult::kCanceledByUser;
        break;
      // Signaling developer action to fix issues with provided data.
      case webapps::InstallResultCode::kInstallURLLoadFailed:
      case webapps::InstallResultCode::kInstallURLRedirected:
      case webapps::InstallResultCode::kNotValidManifestForWebApp:
      case webapps::InstallResultCode::kNotInstallable:
        install_result = blink::mojom::WebInstallServiceResult::kDataError;
        uma_result = web_app::WebInstallServiceResult::kInstallCommandFailed;
        break;
      // Cases where the install could not proceed due to missing
      // infrastructure.
      case webapps::InstallResultCode::kWebAppProviderNotReady:
      case webapps::InstallResultCode::kInstallTaskDestroyed:
        install_result = blink::mojom::WebInstallServiceResult::kAbortError;
        uma_result = web_app::WebInstallServiceResult::kUnexpectedFailure;
        break;
      // An install for the same document was already in progress.
      case webapps::InstallResultCode::kInstallAlreadyInProgress:
        install_result = blink::mojom::WebInstallServiceResult::kAbortError;
        uma_result = web_app::WebInstallServiceResult::kInstallInProgress;
        break;
      default:
        install_result = blink::mojom::WebInstallServiceResult::kAbortError;
        // Catch all for any other failures during the install commands.
        // For more fine grained error codes, see the histogram emitted by
        // the commands - See
        // "WebApp.InstallCommand{InstallCommand}{WebAppType}.ResultCode",
        // and `RecordInstallMetrics` in `command_metrics.h`.
        uma_result = web_app::WebInstallServiceResult::kInstallCommandFailed;
        break;
    }
  }

  std::move(callback_with_metrics).Run(uma_result, install_result);
}

void WebInstallServiceImpl::OnManifestLaunchIconRead(
    InstallFromManifestCallbackWithMetrics callback_with_metrics,
    webapps::AppId app_id,
    std::u16string app_title,
    std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
    IconMetadataFromDisk icon_metadata) {
  if (IsInitiatingPageGoneOrChanged()) {
    std::move(callback_with_metrics)
        .Run(web_app::WebInstallServiceResult::kUnexpectedFailure,
             blink::mojom::WebInstallServiceResult::kAbortError);
    return;
  }
  auto icon_it = icon_metadata.icons_map.find(kIconSizeForLaunchDialog);
  SkBitmap icon;
  if (icon_it != icon_metadata.icons_map.end()) {
    icon = std::move(icon_it->second);
  }
  if (!icon.drawsNothing() && icon_metadata.purpose == IconPurpose::MASKABLE) {
    // The icon manager selects a maskable icon only on Mac and CrOS.
    web_app::MaskIconOnOs(
        std::move(icon),
        base::BindOnce(&WebInstallServiceImpl::OnManifestLaunchIconFinalized,
                       weak_ptr_factory_.GetWeakPtr(),
                       std::move(callback_with_metrics), app_id,
                       std::move(app_title), std::move(install_tracker)));
    return;
  }

  OnManifestLaunchIconFinalized(std::move(callback_with_metrics), app_id,
                                std::move(app_title),
                                std::move(install_tracker), std::move(icon));
}

void WebInstallServiceImpl::OnManifestLaunchIconFinalized(
    InstallFromManifestCallbackWithMetrics callback_with_metrics,
    webapps::AppId app_id,
    std::u16string app_title,
    std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
    const SkBitmap icon_to_use) {
  if (IsInitiatingPageGoneOrChanged()) {
    std::move(callback_with_metrics)
        .Run(WebInstallServiceResult::kUnexpectedFailure,
             blink::mojom::WebInstallServiceResult::kAbortError);
    return;
  }
  auto* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  auto* provider = WebAppProvider::GetForWebApps(profile);
  CHECK(provider);
  provider->scheduler().ScheduleCallback<AppLock>(
      "ShowManifestLaunchDialog", AppLockDescription(app_id),
      base::BindOnce(&WebInstallServiceImpl::ShowManifestLaunchDialogWithLock,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(callback_with_metrics), app_id,
                     std::move(app_title), std::move(install_tracker),
                     icon_to_use),
      base::DoNothing());
}

void WebInstallServiceImpl::ShowManifestLaunchDialogWithLock(
    InstallFromManifestCallbackWithMetrics callback_with_metrics,
    webapps::AppId app_id,
    std::u16string app_title,
    std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
    SkBitmap icon,
    AppLock& lock,
    base::DictValue& debug_value) {
  base::TrimWhitespace(app_title, base::TRIM_ALL, &app_title);
  if (IsInitiatingPageGoneOrChanged() ||
      !lock.registrar().AppMatches(app_id,
                                   WebAppFilter::LaunchableFromInstallApi()) ||
      (icon.drawsNothing() && app_title.empty())) {
    std::move(callback_with_metrics)
        .Run(WebInstallServiceResult::kUnexpectedFailure,
             blink::mojom::WebInstallServiceResult::kAbortError);
    return;
  }
  if (icon.drawsNothing()) {
    icon = *CreateDefaultApplicationIcon(kIconSizeForLaunchDialog).bitmap();
  }
  auto* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  lock.ui_manager().TriggerLaunchDialogForBackgroundInstall(
      web_contents(), app_id, profile, base::UTF16ToUTF8(app_title), icon,
      base::BindOnce(&WebInstallServiceImpl::OnManifestLaunchDialogClosed,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(callback_with_metrics), app_id,
                     std::move(install_tracker)));
}

void WebInstallServiceImpl::OnManifestLaunchDialogClosed(
    InstallFromManifestCallbackWithMetrics callback_with_metrics,
    webapps::AppId app_id,
    std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
    bool accepted) {
  if (IsInitiatingPageGoneOrChanged()) {
    accepted = false;
  }

  // Update the installed_by field if the user accepted the launch.
  if (accepted) {
    auto* profile =
        Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
    auto* provider = WebAppProvider::GetForWebApps(profile);
    CHECK(provider);

    provider->scheduler().ScheduleCallback<AppLock>(
        "CheckInstalledByAndMaybeUpdate", AppLockDescription(app_id),
        base::BindOnce(&CheckInstalledByAndMaybeUpdate, provider->clock().Now(),
                       last_committed_url_, app_id),
        /*on_complete=*/base::DoNothing());
  }

  // For privacy reasons, only resolve with kSuccess if the user accepted.
  std::move(callback_with_metrics)
      .Run(web_app::WebInstallServiceResult::kSuccessAlreadyInstalled,
           accepted ? blink::mojom::WebInstallServiceResult::kSuccess
                    : blink::mojom::WebInstallServiceResult::kAbortError);
}

bool WebInstallServiceImpl::IsInstallInProgress() const {
  return install_in_progress_;
}

base::ScopedClosureRunner WebInstallServiceImpl::ReserveInstallInProgress() {
  install_in_progress_ = true;
  // Snapshot the Page for the install operation, which can outlive the document
  // service or be BFCached, and needs to detect if the page navigated away.
  initiating_page_ = render_frame_host().GetPage().GetWeakPtr();
  initiating_page_changed_during_install_ = false;
  return base::ScopedClosureRunner(
      base::BindOnce(&WebInstallServiceImpl::ReleaseInstallInProgress,
                     weak_ptr_factory_.GetWeakPtr()));
}

void WebInstallServiceImpl::ReleaseInstallInProgress() {
  install_in_progress_ = false;
  initiating_page_.reset();
  initiating_page_changed_during_install_ = false;
}

bool WebInstallServiceImpl::IsInitiatingPageGoneOrChanged() const {
  return initiating_page_changed_during_install_ || !initiating_page_ ||
         !initiating_page_->IsPrimary();
}

mojo::PendingRemote<network::mojom::URLLoaderNetworkServiceObserver>
WebInstallServiceImpl::CreateURLLoaderNetworkObserver() {
  return render_frame_host()
      .GetStoragePartition()
      ->CreateURLLoaderNetworkObserverForFrame(
          render_frame_host().GetGlobalId());
}

void WebInstallServiceImpl::RequestWebInstallPermission(
    base::OnceCallback<void(const std::vector<content::PermissionResult>&)>
        callback) {
  content::BrowserContext* const browser_context =
      render_frame_host().GetBrowserContext();
  if (!browser_context) {
    std::move(callback).Run(
        std::vector<content::PermissionResult>({content::PermissionResult(
            PermissionStatus::DENIED,
            content::PermissionStatusSource::UNSPECIFIED)}));
    return;
  }

  content::PermissionController* const permission_controller =
      browser_context->GetPermissionController();
  if (!permission_controller) {
    std::move(callback).Run(
        std::vector<content::PermissionResult>({content::PermissionResult(
            PermissionStatus::DENIED,
            content::PermissionStatusSource::UNSPECIFIED)}));
    return;
  }

  // Check if the permission status is already set.
  content::PermissionResult permission_status =
      permission_controller->GetPermissionResultForCurrentDocument(
          content::PermissionDescriptorUtil::
              CreatePermissionDescriptorForPermissionType(
                  blink::PermissionType::WEB_APP_INSTALLATION),
          &render_frame_host());
  switch (permission_status.status) {
    case PermissionStatus::GRANTED:
      std::move(callback).Run(
          std::vector<content::PermissionResult>({content::PermissionResult(
              PermissionStatus::GRANTED,
              content::PermissionStatusSource::UNSPECIFIED)}));
      return;
    case PermissionStatus::DENIED:
      std::move(callback).Run(
          std::vector<content::PermissionResult>({content::PermissionResult(
              PermissionStatus::DENIED,
              content::PermissionStatusSource::UNSPECIFIED)}));
      return;
    case PermissionStatus::ASK:
      break;
  }

  // User activation was verified and consumed in the browser before reaching
  // this point.
  permission_controller->RequestPermissionsFromCurrentDocument(
      &render_frame_host(),
      content::PermissionRequestDescription(
          content::PermissionDescriptorUtil::
              CreatePermissionDescriptorForPermissionType(
                  blink::PermissionType::WEB_APP_INSTALLATION),
          /*user_gesture=*/true),
      std::move(callback));
}

}  // namespace web_app
