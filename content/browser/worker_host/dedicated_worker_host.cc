// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/worker_host/dedicated_worker_host.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/check.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/safety_checks.h"
#include "base/strings/strcat.h"
#include "build/build_config.h"
#include "content/browser/background_sync/one_shot_background_sync_service_impl.h"
#include "content/browser/background_sync/periodic_background_sync_service_impl.h"
#include "content/browser/blob_storage/chrome_blob_storage_context.h"
#include "content/browser/broadcast_channel/broadcast_channel_provider.h"
#include "content/browser/broadcast_channel/broadcast_channel_service.h"
#include "content/browser/code_cache/generated_code_cache_context.h"
#include "content/browser/cross_origin_storage/cross_origin_storage_types.h"
#include "content/browser/devtools/dedicated_worker_devtools_agent_host.h"
#include "content/browser/devtools/devtools_instrumentation.h"
#include "content/browser/devtools/worker_devtools_manager.h"
#include "content/browser/file_system_access/file_system_access_manager_impl.h"
#include "content/browser/loader/content_security_notifier.h"
#include "content/browser/loader/url_loader_factory_utils.h"
#include "content/browser/renderer_host/code_cache_host_impl.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/local_network_access_util.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/browser/service_worker/service_worker_client.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_main_resource_handle.h"
#include "content/browser/service_worker/service_worker_security_utils.h"
#include "content/browser/storage_partition_impl.h"
#include "content/browser/url_loader_factory_params_helper.h"
#include "content/browser/websockets/websocket_connector_impl.h"
#include "content/browser/webtransport/web_transport_connector_impl.h"
#include "content/browser/worker_host/dedicated_worker_host_factory_impl.h"
#include "content/browser/worker_host/dedicated_worker_hosts_for_document.h"
#include "content/browser/worker_host/dedicated_worker_service_impl.h"
#include "content/browser/worker_host/worker_script_fetcher.h"
#include "content/browser/worker_host/worker_util.h"
#include "content/common/features.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/disallow_activation_reason.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_descriptor_util.h"
#include "content/public/browser/service_worker_context.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/common/child_process_id_util.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_switches.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "net/base/isolation_info.h"
#include "net/cookies/cookie_setting_override.h"
#include "net/http/http_response_headers.h"
#include "net/storage_access_api/status.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/cross_origin_embedder_policy.h"
#include "services/network/public/cpp/document_isolation_policy.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "services/network/public/mojom/blocked_by_response_reason.mojom.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "storage/browser/blob/blob_url_store_impl.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/service_worker/service_worker_scope_match.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/blink/public/mojom/back_forward_cache_not_restored_reasons.mojom.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom.h"
#include "third_party/blink/public/mojom/loader/fetch_client_settings_object.mojom.h"
#include "third_party/blink/public/mojom/script_source_location.mojom.h"
#include "third_party/blink/public/mojom/worker/dedicated_worker_host_factory.mojom.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"

#if !BUILDFLAG(IS_ANDROID)
#include "content/browser/direct_sockets/direct_sockets_service_impl.h"
#endif

namespace content {

namespace {

base::flat_set<url::Origin> ComputeCreatorCosScopeCeiling(
    DedicatedWorkerServiceImpl* service,
    const DedicatedWorkerCreator& creator,
    RenderFrameHostImpl* ancestor_render_frame_host) {
  if (!base::FeatureList::IsEnabled(blink::features::kCrossOriginStorage)) {
    return {};
  }
  if (std::holds_alternative<GlobalRenderFrameHostId>(creator)) {
    if (ancestor_render_frame_host &&
        ancestor_render_frame_host->lifecycle_state() !=
            RenderFrameHostImpl::LifecycleStateImpl::kSpeculative &&
        ancestor_render_frame_host->lifecycle_state() !=
            RenderFrameHostImpl::LifecycleStateImpl::kPendingCommit &&
        ancestor_render_frame_host->GetLastCommittedURL()
            .SchemeIsHTTPOrHTTPS() &&
        ancestor_render_frame_host->GetLastResponseHead()) {
      return ParseCrossOriginStorageAllowOrigin(
          ancestor_render_frame_host->GetLastResponseHead()->headers.get());
    }
    return {};
  }
  if (std::holds_alternative<blink::DedicatedWorkerToken>(creator)) {
    if (DedicatedWorkerHost* parent = service->GetDedicatedWorkerHostFromToken(
            std::get<blink::DedicatedWorkerToken>(creator))) {
      return parent->creator_cos_scope_ceiling();
    }
  }
  return {};
}

}  // namespace

DedicatedWorkerHost::DedicatedWorkerHost(
    DedicatedWorkerServiceImpl* service,
    const blink::DedicatedWorkerToken& token,
    RenderProcessHost* worker_process_host,
    DedicatedWorkerCreator creator,
    WeakDocumentPtr ancestor_document,
    const url::Origin& creator_origin,
    const blink::StorageKey& worker_storage_key,
    const url::Origin& renderer_origin,
    const net::IsolationInfo& isolation_info,
    network::mojom::ClientSecurityStatePtr creator_client_security_state,
    const PolicyContainerPolicies& creator_policies,
    base::WeakPtr<CrossOriginEmbedderPolicyReporter> creator_coep_reporter,
    const base::UnguessableToken& creator_network_restrictions_id,
    mojo::PendingReceiver<blink::mojom::DedicatedWorkerHost> host,
    net::StorageAccessApiStatus storage_access_api_status,
    const network::PermissionsPolicy* creator_permissions_policy,
    network::ParsedPermissionsPolicy allow_parameter)
    : service_(service),
      token_(token),
      worker_process_host_(worker_process_host),
      creator_(creator),
      ancestor_document_(std::move(ancestor_document)),
      creator_origin_(creator_origin),
      worker_storage_key_(worker_storage_key),
      renderer_origin_(renderer_origin),
      isolation_info_(isolation_info),
      reporting_source_(base::UnguessableToken::Create()),
      creator_client_security_state_(std::move(creator_client_security_state)),
      host_receiver_(this, std::move(host)),
      creator_coep_reporter_(std::move(creator_coep_reporter)),
      code_cache_host_receivers_(GetProcessHost()
                                     ->GetStoragePartition()
                                     ->GetGeneratedCodeCacheContext()),
      storage_access_api_status_(storage_access_api_status),
      network_restrictions_id_(base::UnguessableToken::Create()),
      creator_network_restrictions_id_(creator_network_restrictions_id),
      creator_policies_(creator_policies.Clone()),
      creator_cos_scope_ceiling_(ComputeCreatorCosScopeCeiling(
          service,
          creator_,
          RenderFrameHostImpl::From(
              ancestor_document_.AsRenderFrameHostIfValid()))),
      creator_permissions_policy_(network::PermissionsPolicy::CopyStateFrom(
          creator_permissions_policy)),
      allow_parameter_(std::move(allow_parameter)) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(worker_process_host_, base::NotFatalUntil::M160);
  CHECK(worker_process_host_->IsInitializedAndNotDead(),
        base::NotFatalUntil::M160);
  CHECK(creator_client_security_state_, base::NotFatalUntil::M160);

  // This function is known to be heap allocation heavy and performance
  // critical. Extra memory safety checks can introduce regression
  // (https://crbug.com/414710225) and these are disabled here.
  base::ScopedSafetyChecksExclusion scoped_unsafe;

  // TODO(https://crbug.com/11990077): Once we add more stuff to
  // `blink::StorageKey`, DCHECK that `storage_key` is consistent with
  // `isolation_info_` here (i.e. their origin and top frame origin match).
  if (base::FeatureList::IsEnabled(
          blink::features::kCSPSandboxedWorkerOpaqueOrigin) &&
      worker_storage_key_.origin().opaque()) {
    UpdateIsolationInfoAndStorageAccessForOpaqueOrigin();
  }

  scoped_process_host_observation_.Observe(worker_process_host_.get());

  service_->NotifyWorkerCreated(this);

  auto* ancestor_render_frame_host = GetAncestorRenderFrameHost();
  if (ancestor_render_frame_host) {
    DedicatedWorkerHostsForDocument::GetOrCreateForCurrentDocument(
        ancestor_render_frame_host)
        ->Add(weak_factory_.GetSafeRef());
  }
}

DedicatedWorkerHost::~DedicatedWorkerHost() {
  // This function is known to be heap allocation heavy and performance
  // critical. Extra memory safety checks can introduce regression
  // (https://crbug.com/414710225) and these are disabled here.
  base::ScopedSafetyChecksExclusion scoped_unsafe;

  // If this instance is being destroyed because its mojo connection was
  // disconnected, then the destruction of the `service_worker_handle_` could
  // end up causing this instance to be deleted again through
  // RenderProcessExited, if that handle was the only thing keeping the
  // RenderProcessHost alive. Stop observing the RenderProcessHost right away to
  // avoid this issue. See https://crbug.com/383067308
  scoped_process_host_observation_.Reset();

  // This DedicatedWorkerHost is destroyed via either the mojo disconnection
  // or RenderProcessHostObserver. This destruction should be called before
  // the observed render process host (`worker_process_host_`) is destroyed.

  auto* ancestor_render_frame_host = GetAncestorRenderFrameHost();
  if (ancestor_render_frame_host) {
    DedicatedWorkerHostsForDocument::GetOrCreateForCurrentDocument(
        ancestor_render_frame_host)
        ->Remove(weak_factory_.GetSafeRef());
  }

  if (auto* lock_manager = GetStoragePartitionImpl()->GetLockManager()) {
    lock_manager->RemoveLockObserver(GetToken().value());
  }

  GetStoragePartitionImpl()->ClearNetworkRestrictionsAfterDelay({
      network_restrictions_id_,
  });

  // Send any final reports and allow the reporting configuration to be
  // removed. Note that the RenderProcessHost and the associated
  // StoragePartition outlives `this`.
  worker_process_host_->GetStoragePartition()
      ->GetNetworkContext()
      ->SendReportsAndRemoveSource(reporting_source_);

  service_->NotifyBeforeWorkerDestroyed(token_, creator_);

  WorkerDevToolsManager::GetInstance().WorkerDestroyed(this);
}

GlobalRenderFrameHostId DedicatedWorkerHost::GetAncestorRenderFrameHostId()
    const {
  RenderFrameHost* rfh = ancestor_document_.AsRenderFrameHostIfValid();
  return rfh ? rfh->GetGlobalId() : GlobalRenderFrameHostId();
}

RenderFrameHostImpl* DedicatedWorkerHost::GetAncestorRenderFrameHost() const {
  return RenderFrameHostImpl::From(
      ancestor_document_.AsRenderFrameHostIfValid());
}

void DedicatedWorkerHost::BindBrowserInterfaceBrokerReceiver(
    mojo::PendingReceiver<blink::mojom::BrowserInterfaceBroker> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(receiver.is_valid(), base::NotFatalUntil::M160);
  if (base::FeatureList::IsEnabled(
          blink::features::kPermissionsPolicyForDedicatedWorkers)) {
    // Defer binding until `SetPermissionsPolicyHeader()` has initialized
    // `permissions_policy_`, so binders checking `IsFeatureEnabled()` cannot
    // race with header delivery. Because `broker_receiver_` is not yet bound
    // and therefore cannot observe disconnect, watch `host_receiver_` for
    // disconnect until `broker_receiver_` is bound.
    pending_broker_receiver_ = std::move(receiver);
    host_receiver_.set_disconnect_handler(base::BindOnce(
        &DedicatedWorkerHost::OnMojoDisconnect, base::Unretained(this)));
    return;
  }
  broker_receiver_.Bind(std::move(receiver));
  broker_receiver_.set_disconnect_handler(base::BindOnce(
      &DedicatedWorkerHost::OnMojoDisconnect, base::Unretained(this)));
}

void DedicatedWorkerHost::CreateContentSecurityNotifier(
    mojo::PendingReceiver<blink::mojom::ContentSecurityNotifier> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  auto* ancestor_render_frame_host = GetAncestorRenderFrameHost();
  if (!ancestor_render_frame_host) {
    // The ancestor frame may have already been closed. In that case, the worker
    // will soon be terminated too, so abort the connection.
    return;
  }
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<ContentSecurityNotifier>(ancestor_document_),
      std::move(receiver));
}

void DedicatedWorkerHost::CreateLockManager(
    mojo::PendingReceiver<blink::mojom::LockManager> receiver) {
  GetStoragePartitionImpl()->BindLockManager(
      GetWorkerStorageKey(), GetToken().value(), std::move(receiver));
  GetStoragePartitionImpl()->GetLockManager()->AddLockObserver(
      GetToken().value(), this);
}

bool DedicatedWorkerHost::OnLockContention() {
  RenderFrameHostImpl* ancestor_render_frame_host =
      GetAncestorRenderFrameHost();
  if (!ancestor_render_frame_host) {
    // The frame may have already been closed.
    return false;
  }
  if (ancestor_render_frame_host->IsInBackForwardCache()) {
    // Evict the frame from the back-forward cache to avoid deadlock.
    ancestor_render_frame_host->EvictFromBackForwardCacheWithReason(
        BackForwardCacheMetrics::NotRestoredReason::kWebLocksContention);
    return true;
  }
  return false;
}

void DedicatedWorkerHost::OnMojoDisconnect() {
  // This function is known to be heap allocation heavy and performance
  // critical. Extra memory safety checks can introduce regression
  // (https://crbug.com/414710225) and these are disabled here.
  base::ScopedSafetyChecksExclusion scoped_unsafe;

  delete this;
}

void DedicatedWorkerHost::RenderProcessExited(
    RenderProcessHost* render_process_host,
    const ChildProcessTerminationInfo& info) {
  // This function is known to be heap allocation heavy and performance
  // critical. Extra memory safety checks can introduce regression
  // (https://crbug.com/414710225) and these are disabled here.
  base::ScopedSafetyChecksExclusion scoped_unsafe;

  CHECK_EQ(worker_process_host_, render_process_host,
           base::NotFatalUntil::M160);

  delete this;
}

void DedicatedWorkerHost::InProcessRendererExiting(
    RenderProcessHost* render_process_host) {
  // This function is known to be heap allocation heavy and performance
  // critical. Extra memory safety checks can introduce regression
  // (https://crbug.com/414710225) and these are disabled here.
  base::ScopedSafetyChecksExclusion scoped_unsafe;

  CHECK_EQ(worker_process_host_, render_process_host,
           base::NotFatalUntil::M160);

  delete this;
}

void DedicatedWorkerHost::RenderProcessHostDestroyed(
    RenderProcessHost* render_process_host) {
  // This is never reached as either RenderProcessExited() or
  // InProcessRendererExiting() is guaranteed to be called before this function
  // and `this` is deleted there.
  NOTREACHED();
}

void DedicatedWorkerHost::StartScriptLoad(
    const GURL& script_url,
    network::mojom::CredentialsMode credentials_mode,
    blink::mojom::FetchClientSettingsObjectPtr
        outside_fetch_client_settings_object,
    mojo::PendingRemote<blink::mojom::BlobURLToken> blob_url_token,
    mojo::Remote<blink::mojom::DedicatedWorkerHostFactoryClient> client,
    net::StorageAccessApiStatus storage_access_api_status) {
  script_request_url_ = script_url;
  TRACE_EVENT("loading", "DedicatedWorkerHost::StartScriptLoad", "script_url",
              script_url);
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

  CHECK(!client_, base::NotFatalUntil::M160);
  CHECK(client, base::NotFatalUntil::M160);
  client_ = std::move(client);

  auto* storage_partition_impl = GetStoragePartitionImpl();

  // Get nearest ancestor RenderFrameHost in order to determine the
  // top-frame origin to use for the network isolation key.
  RenderFrameHostImpl* nearest_ancestor_render_frame_host =
      GetAncestorRenderFrameHost();
  if (!nearest_ancestor_render_frame_host) {
    ScriptLoadStartFailed(network::URLLoaderCompletionStatus(net::ERR_ABORTED));
    return;
  }

  scoped_refptr<network::SharedURLLoaderFactory> blob_url_loader_factory;
  if (script_url.SchemeIsBlob()) {
    if (!blob_url_token) {
      mojo::ReportBadMessage("DWH_NO_BLOB_URL_TOKEN");
      return;
    }
    blob_url_loader_factory =
        ChromeBlobStorageContext::URLLoaderFactoryForToken(
            storage_partition_impl, std::move(blob_url_token));
  } else if (blob_url_token) {
    mojo::ReportBadMessage("DWH_NOT_BLOB_URL");
    return;
  }

  RenderFrameHostImpl* creator_render_frame_host = nullptr;
  DedicatedWorkerHost* creator_worker = nullptr;

  std::visit(absl::Overload(
                 [&](const GlobalRenderFrameHostId& render_frame_host_id) {
                   creator_render_frame_host =
                       RenderFrameHostImpl::FromID(render_frame_host_id);
                 },
                 [&](blink::DedicatedWorkerToken dedicated_worker_token) {
                   creator_worker = service_->GetDedicatedWorkerHostFromToken(
                       dedicated_worker_token);
                 }),
             creator_);

  if (!creator_render_frame_host && !creator_worker) {
    ScriptLoadStartFailed(network::URLLoaderCompletionStatus(net::ERR_ABORTED));
    return;
  }

  // At this point there is either a creator frame or a creator worker.
  //
  // This may change at some point in the future if dedicated workers can be
  // nested inside shared workers, as the HTML spec dictates. For now, nesting
  // is only supported for dedicated workers inside dedicated workers, so the
  // following invariant holds. If and when this changes, conditionals below
  // should be revisited to account for the novel possibility of a creator
  // shared worker.
  CHECK_NE(creator_render_frame_host == nullptr, creator_worker == nullptr,
           base::NotFatalUntil::M160);

  // Set if the subresource loader factories support file URLs so that we can
  // recreate the factories after Network Service crashes.
  // TODO(nhiroki): Currently this flag is calculated based on the request
  // initiator origin to keep consistency with WorkerScriptFetcher, but probably
  // this should be calculated based on the worker origin as the factories be
  // used for subresource loading on the worker.
  file_url_support_ = DoesCreatorAllowFileUrlSupport(
      creator_origin_,
      [&]() -> const blink::web_pref::WebPreferences* {
        return creator_render_frame_host
                   ? &creator_render_frame_host->GetOrCreateWebPreferences()
                   : nullptr;
      },
      creator_worker ? creator_worker->file_url_support() : false);

  // For blob URL workers, inherit the controller from the worker's parent.
  // See https://w3c.github.io/ServiceWorker/#control-and-use-worker-client
  // Also, we need the worker's parent to set FetchEvent::client_id.
  base::WeakPtr<ServiceWorkerClient> parent_service_worker_client;
  if (creator_render_frame_host) {
    // The creator of this worker is a frame.
    parent_service_worker_client =
        creator_render_frame_host->GetLastCommittedServiceWorkerClient();
  } else {
    parent_service_worker_client = creator_worker->GetServiceWorkerClient();
  }
  if (parent_service_worker_client &&
      !service_worker_security_utils::
          AreOriginsCompatibleForServiceWorkerClient(
              creator_origin_, parent_service_worker_client->key().origin())) {
    parent_service_worker_client = nullptr;
  }
  std::string fetch_event_client_id;
  if (parent_service_worker_client) {
    fetch_event_client_id = parent_service_worker_client->client_uuid();
  }

  service_worker_handle_ = std::make_unique<ServiceWorkerMainResourceHandle>(
      storage_partition_impl->GetServiceWorkerContext(), base::DoNothing(),
      std::move(fetch_event_client_id),
      std::move(parent_service_worker_client));

  network::mojom::ClientSecurityStatePtr client_security_state;
  if (creator_render_frame_host) {
    client_security_state =
        creator_render_frame_host->BuildClientSecurityStateForWorkers();
  } else {
    client_security_state = creator_worker->client_security_state()->Clone();
  }

  // Get a storage domain.
  auto partition_domain =
      nearest_ancestor_render_frame_host->GetSiteInstance()->GetPartitionDomain(
          storage_partition_impl);

  TRACE_EVENT_BEGIN(
      "loading", "WorkerScriptFetcher CreateAndStart",
      perfetto::NamedTrack::FromPointer("content::DedicatedWorkerHost", this));
  WorkerScriptFetcher::CreateAndStart(
      worker_process_host_->GetDeprecatedID(), token_, script_url,
      *nearest_ancestor_render_frame_host, creator_render_frame_host,
      creator_worker,
      nearest_ancestor_render_frame_host->ComputeSiteForCookies(),
      creator_origin_, worker_storage_key_,
      nearest_ancestor_render_frame_host->GetIsolationInfoForSubresources(),
      std::move(client_security_state), credentials_mode,
      std::move(outside_fetch_client_settings_object),
      network::mojom::RequestDestination::kWorker, file_url_support_,
      storage_partition_impl->GetServiceWorkerContext(),
      service_worker_handle_.get(), std::move(blob_url_loader_factory), nullptr,
      storage_partition_impl, partition_domain, GetDevToolsToken().value(),
      /*require_cross_site_request_for_cookies=*/false,
      storage_access_api_status, network_restrictions_id_,
      creator_network_restrictions_id_, creator_policies_.Clone(),
      base::BindOnce(&DedicatedWorkerHost::DidStartScriptLoad,
                     weak_factory_.GetWeakPtr()));
}

void DedicatedWorkerHost::ReportNoBinderForInterface(const std::string& error) {
  broker_receiver_.ReportBadMessage(error + " for the dedicated worker scope");
}

DedicatedWorkerHost::DedicatedWorkerInterfaceBroker::
    DedicatedWorkerInterfaceBroker(DedicatedWorkerHost& host)
    : host_(host), impl_(&host) {}

DedicatedWorkerHost::DedicatedWorkerInterfaceBroker::
    ~DedicatedWorkerInterfaceBroker() = default;

void DedicatedWorkerHost::DedicatedWorkerInterfaceBroker::GetInterface(
    mojo::GenericPendingReceiver receiver) {
  CHECK(receiver.interface_name().has_value());
  const std::string& interface_name = *receiver.interface_name();
  const bool bypass_killswitch =
      interface_name == blink::mojom::DedicatedWorkerHostFactory::Name_;
  if (!host_->VerifyScriptLoadStarted(interface_name, bypass_killswitch)) {
    return;
  }
  impl_.GetInterface(std::move(receiver));
}

bool DedicatedWorkerHost::VerifyScriptLoadStarted(
    std::string_view interface_name,
    bool bypass_killswitch) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  if (script_load_started_) {
    return true;
  }
  if (!bypass_killswitch &&
      !base::FeatureList::IsEnabled(
          features::kVerifyScriptLoadStartedForDedicatedWorkerBinders)) {
    return true;
  }
  if (broker_receiver_.is_bound() && mojo::IsInMessageDispatch()) {
    broker_receiver_.ReportBadMessage(
        base::StrCat({interface_name, " called before script load started"}));
  }
  return false;
}

void DedicatedWorkerHost::DidStartScriptLoad(
    std::optional<WorkerScriptFetcherResult> result) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  // WorkerScriptFetcher CreateAndStart
  TRACE_EVENT_END("loading", perfetto::NamedTrack::FromPointer(
                                 "content::DedicatedWorkerHost", this));
  TRACE_EVENT("loading", "DedicatedWorkerHost::DidStartScriptLoad",
              "final_response_url", script_request_url_);

  // This function is known to be heap allocation heavy and performance
  // critical. Extra memory safety checks can introduce regression
  // (https://crbug.com/414710225) and these are disabled here.
  base::ScopedSafetyChecksExclusion scoped_unsafe;

  if (!result) {
    ScriptLoadStartFailed(network::URLLoaderCompletionStatus(net::ERR_ABORTED));
    return;
  }

  // The final response URL is derived from data that may have been supplied by
  // a renderer (e.g., via the URL list of a service worker provided response),
  // so make sure the worker process is allowed to commit it before adopting it
  // as this worker's URL.
  //
  // Only grant commit permissions if the URL is same-origin with the worker's
  // expected origin (e.g. for Isolated Web Apps or extensions).
  if (worker_storage_key_.origin().IsSameOriginWith(
          result->final_response_url)) {
    ChildProcessSecurityPolicyImpl::GetInstance()->GrantCommitURL(
        worker_process_host_->GetDeprecatedID(), result->final_response_url);
  } else {
    const bool was_fetched_via_service_worker =
        result->main_script_load_params &&
        result->main_script_load_params->response_head &&
        result->main_script_load_params->response_head
            ->was_fetched_via_service_worker;
    RenderFrameHostImpl* ancestor_rfh = GetAncestorRenderFrameHost();
    const bool allows_cross_origin_by_web_prefs =
        ancestor_rfh && DoesWebPreferencesAllowCrossOriginWorkerScript(
                            worker_storage_key_.origin(),
                            ancestor_rfh->GetOrCreateWebPreferences());
    if (!IsCrossOriginWorkerResponseAllowed(
            worker_storage_key_.origin(), script_request_url_,
            result->final_response_url,
            {
                .worker_type = WorkerScriptType::kDedicatedWorker,
                .renderer_origin_is_opaque = renderer_origin_.opaque(),
                .was_fetched_via_service_worker =
                    was_fetched_via_service_worker,
                .file_url_support = file_url_support_,
                .allows_cross_origin_by_web_prefs =
                    allows_cross_origin_by_web_prefs,
            },
            GetStoragePartitionImpl()->browser_context())) {
      ScriptLoadStartFailed(
          network::URLLoaderCompletionStatus(net::ERR_ABORTED));
      return;
    }
  }
  if (!ChildProcessSecurityPolicyImpl::GetInstance()->CanCommitURL(
          worker_process_host_->GetID(), result->final_response_url)) {
    ScriptLoadStartFailed(network::URLLoaderCompletionStatus(net::ERR_ABORTED));
    return;
  }

  final_response_url_ = result->final_response_url;
  service_->NotifyWorkerFinalResponseURLDetermined(token_,
                                                   result->final_response_url);

  // TODO(cammie): Change this approach when we support shared workers
  // creating dedicated workers, as there might be no ancestor frame.
  RenderFrameHostImpl* ancestor_render_frame_host =
      GetAncestorRenderFrameHost();
  if (!ancestor_render_frame_host) {
    ScriptLoadStartFailed(network::URLLoaderCompletionStatus(net::ERR_ABORTED));
    return;
  }

  // https://html.spec.whatwg.org/C/#run-a-worker
  if (result->final_response_url.SchemeIsLocal()) {
    // TODO(crbug.com/40053797): Inherit from the file creator instead
    // once creator policies are persisted through the filesystem store.
    worker_client_security_state_ = creator_client_security_state_->Clone();
  } else {
    CHECK(result->main_script_load_params);
    CHECK(result->main_script_load_params->response_head,
          base::NotFatalUntil::M160);
    CHECK(result->main_script_load_params->response_head->parsed_headers,
          base::NotFatalUntil::M160);

    if (SiteIsolationPolicy::ShouldUrlUseApplicationIsolationLevel(
            ancestor_render_frame_host->GetBrowserContext(),
            result->final_response_url)) {
      GetContentClient()->browser()->EnsureRequiredHeadersForIsolatedApp(
          ancestor_render_frame_host->GetBrowserContext(),
          result->final_response_url,
          result->main_script_load_params->response_head.get(),
          /*frame_tree_node=*/std::nullopt);
    }

    worker_client_security_state_ = network::mojom::ClientSecurityState::New();
    worker_client_security_state_->ip_address_space = CalculateIPAddressSpace(
        result->final_response_url,
        result->main_script_load_params->response_head.get(),
        GetContentClient()->browser());
    worker_client_security_state_->is_web_secure_context =
        network::IsUrlPotentiallyTrustworthy(result->final_response_url) &&
        creator_client_security_state_->is_web_secure_context;

    worker_client_security_state_->local_network_access_request_policy =
        DeriveLocalNetworkAccessRequestPolicy(
            worker_client_security_state_->ip_address_space,
            worker_client_security_state_->is_web_secure_context,
            LocalNetworkAccessRequestContext::kWorker);

    // Check for policy overrides on LNA. For dedicated workers, we apply
    // policy based on origin of the document that owns the worker.
    // TODO(crbug.com/452389539): Centralize these policy overrides.
    ContentBrowserClient* client = GetContentClient()->browser();
    BrowserContext* context = ancestor_render_frame_host->GetBrowserContext();
    url::Origin origin = ancestor_render_frame_host->GetLastCommittedOrigin();
    ContentBrowserClient::LocalNetworkAccessRequestPolicyOverride
        policy_override = client->ShouldOverrideLocalNetworkAccessRequestPolicy(
            context, origin);
    worker_client_security_state_->local_network_access_request_policy =
        OverrideLocalNetworkAccessPolicy(
            worker_client_security_state_->local_network_access_request_policy,
            policy_override);

    // > 14.6 Otherwise, set worker global scope's embedder policy to the result
    // of obtaining an embedder policy from response.
    worker_client_security_state_->cross_origin_embedder_policy =
        result->main_script_load_params->response_head->parsed_headers
            ->cross_origin_embedder_policy;
  }

  // The worker global scope's document isolation policy is the same as its
  // creator.
  worker_client_security_state_->document_isolation_policy =
      creator_client_security_state_->document_isolation_policy;

  policy_container_host_ = base::MakeRefCounted<PolicyContainerHost>(
      std::move(result->policy_container_policies));

  // A worker sandboxed without `allow-same-origin` has an opaque origin. Update
  // the browser-side worker storage key, renderer origin, isolation info, and
  // storage access status to match the opaque origin before creating reporters
  // and subresource loader factories.
  const bool is_csp_sandboxed =
      IsSandboxedToOpaqueOrigin(policy_container_host_->policies());
  const bool had_initial_opaque_storage_key =
      worker_storage_key_.origin().opaque();
  bool did_update_storage_key_for_csp_sandbox = false;
  if (is_csp_sandboxed &&
      base::FeatureList::IsEnabled(
          blink::features::kCSPSandboxedWorkerOpaqueOrigin)) {
    if (!had_initial_opaque_storage_key) {
      worker_storage_key_ = DeriveOpaqueStorageKey(worker_storage_key_);
      renderer_origin_ = worker_storage_key_.origin();
      did_update_storage_key_for_csp_sandbox = true;
    }
    UpdateIsolationInfoAndStorageAccessForOpaqueOrigin();
  }

  auto* storage_partition = GetStoragePartitionImpl();

  // Create a COEP reporter with worker's policy.
  const network::CrossOriginEmbedderPolicy& coep =
      worker_client_security_state_->cross_origin_embedder_policy;
  coep_reporter_ = std::make_unique<CrossOriginEmbedderPolicyReporter>(
      storage_partition->GetWeakPtr(), result->final_response_url,
      coep.reporting_endpoint, coep.report_only_reporting_endpoint,
      reporting_source_, isolation_info_.network_anonymization_key());
  mojo::PendingReceiver<blink::mojom::ReportingObserver>
      coep_reporting_observer;
  mojo::PendingRemote<blink::mojom::ReportingObserver> coep_reporting_remote;
  coep_reporting_observer =
      coep_reporting_remote.InitWithNewPipeAndPassReceiver();
  coep_reporter_->BindObserver(std::move(coep_reporting_remote));

  // Create a DIP reporter with worker's policy.
  const network::DocumentIsolationPolicy& dip =
      worker_client_security_state_->document_isolation_policy;
  dip_reporter_ = std::make_unique<DocumentIsolationPolicyReporter>(
      storage_partition->GetWeakPtr(), result->final_response_url,
      dip.reporting_endpoint, dip.report_only_reporting_endpoint,
      reporting_source_, isolation_info_.network_anonymization_key());
  mojo::PendingReceiver<blink::mojom::ReportingObserver> dip_reporting_observer;
  mojo::PendingRemote<blink::mojom::ReportingObserver> dip_reporting_remote;
  dip_reporting_observer =
      dip_reporting_remote.InitWithNewPipeAndPassReceiver();
  dip_reporter_->BindObserver(std::move(dip_reporting_remote));

  // > 14.8 If the result of checking a global object's embedder policy with
  // worker global scope, owner, and response is false, then set response to a
  // network error.
  if (!CheckCOEP()) {
    ScriptLoadStartFailed(network::URLLoaderCompletionStatus(
        network::mojom::BlockedByResponseReason::
            kCoepFrameResourceNeedsCoepHeader));
    return;
  }

  // Observe Network Service URLLoaderFactory disconnects when out-of-process or
  // enabled in-process.
  if (url_loader_factory::ShouldObserveURLLoaderFactoryDisconnect()) {
    ObserveNetworkServiceCrash(GetStoragePartitionImpl());
  }

  if (did_update_storage_key_for_csp_sandbox) {
    result->subresource_loader_factories =
        CreateSubresourceLoaderFactoryBundle(ancestor_render_frame_host);
  }

  // Set up the default network loader factory.
  bool bypass_redirect_checks = false;
  result->subresource_loader_factories->pending_default_factory() =
      CreateNetworkFactoryForSubresources(ancestor_render_frame_host,
                                          &bypass_redirect_checks);
  result->subresource_loader_factories->set_bypass_redirect_checks(
      bypass_redirect_checks);

  // A worker sandboxed without `allow-same-origin`, or created by an
  // opaque-origin context, runs with an opaque origin and must never receive
  // the CacheStorageSideDataWriter for its precursor origin's CacheStorage
  // entry. This is a security fix with no web-observable behavior and is not
  // behind a kill switch.
  if ((is_csp_sandboxed || worker_storage_key_.origin().opaque()) &&
      result->main_script_load_params->response_head) {
    result->main_script_load_params->response_head
        ->cache_storage_side_data_writer.reset();
  }
  // An opaque-origin worker is not eligible to use service workers (mirroring
  // `NavigationRequest::CommitNavigation()`). For a worker that already had an
  // opaque StorageKey before script load, the interceptor never created a
  // ServiceWorkerClient, so dropping the handle is unconditional; only the
  // CSP-sandbox-derived drop is web-observable and guarded by the kill switch.
  if (had_initial_opaque_storage_key ||
      (is_csp_sandboxed &&
       base::FeatureList::IsEnabled(
           features::kServiceWorkerDropHandleForCSPSandboxedWorker))) {
    service_worker_handle_.reset();
  }

  blink::mojom::ServiceWorkerContainerInfoForClientPtr container_info;
  blink::mojom::ControllerServiceWorkerInfoPtr controller;
  if (GetServiceWorkerClient()) {
    // TODO(crbug.com/40153087): Propagate dedicated worker ukm::SourceId
    // here.
    mojo::PendingRemote<network::mojom::CrossOriginEmbedderPolicyReporter>
        coep_reporter;
    if (GetWorkerCoepReporter()) {
      GetWorkerCoepReporter()->Clone(
          coep_reporter.InitWithNewPipeAndPassReceiver());
    }

    mojo::PendingRemote<network::mojom::DocumentIsolationPolicyReporter>
        dip_reporter;
    if (dip_reporter_) {
      dip_reporter_->Clone(dip_reporter.InitWithNewPipeAndPassReceiver());
    }
    std::tie(container_info, controller) =
        service_worker_handle_->scoped_service_worker_client()
            ->CommitResponseAndRelease(
                /*rfh_id=*/std::nullopt, policy_container_host_->policies(),
                std::move(coep_reporter), std::move(dip_reporter),
                ukm::kInvalidSourceId);
  }

  script_load_started_ = true;
  client_->OnScriptLoadStarted(
      std::move(container_info), std::move(result->main_script_load_params),
      std::move(result->subresource_loader_factories),
      subresource_loader_updater_.BindNewPipeAndPassReceiver(),
      std::move(controller),
      BindAndPassRemoteForBackForwardCacheControllerHost(),
      policy_container_host_->CreatePolicyContainerForBlink(),
      std::move(coep_reporting_observer), std::move(dip_reporting_observer),
      did_update_storage_key_for_csp_sandbox
          ? std::make_optional(renderer_origin_)
          : std::nullopt);
  if (auto service_worker_client = GetServiceWorkerClient()) {
    service_worker_client->SetContainerReady();
  }
}

void DedicatedWorkerHost::ScriptLoadStartFailed(
    const network::URLLoaderCompletionStatus& status) {
  auto* ancestor_render_frame_host = GetAncestorRenderFrameHost();
  if (ancestor_render_frame_host) {
    // Notify that the loading failed to DevTools. It fires
    // `Network.onLoadingFailed` event.
    devtools_instrumentation::OnWorkerMainScriptLoadingFailed(
        script_request_url_,
        DedicatedWorkerDevToolsAgentHost::GetFor(this)->devtools_worker_token(),
        FrameTreeNode::From(ancestor_render_frame_host),
        ancestor_render_frame_host, status);
  }

  client_->OnScriptLoadStartFailed();
}

StoragePartitionImpl* DedicatedWorkerHost::GetStoragePartitionImpl() {
  return static_cast<StoragePartitionImpl*>(
      GetProcessHost()->GetStoragePartition());
}

mojo::PendingRemote<network::mojom::URLLoaderFactory>
DedicatedWorkerHost::CreateNetworkFactoryForSubresources(
    RenderFrameHostImpl* ancestor_render_frame_host,
    bool* bypass_redirect_checks) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(ancestor_render_frame_host, base::NotFatalUntil::M160);
  CHECK(bypass_redirect_checks, base::NotFatalUntil::M160);

  mojo::PendingRemote<network::mojom::CrossOriginEmbedderPolicyReporter>
      coep_reporter;
  if (GetWorkerCoepReporter()) {
    GetWorkerCoepReporter()->Clone(
        coep_reporter.InitWithNewPipeAndPassReceiver());
  }

  mojo::PendingRemote<network::mojom::DocumentIsolationPolicyReporter>
      dip_reporter;
  if (dip_reporter_) {
    dip_reporter_->Clone(dip_reporter.InitWithNewPipeAndPassReceiver());
  }

  net::CookieSettingOverrides cookie_setting_overrides =
      ancestor_render_frame_host->GetCookieSettingOverrides();
  const bool is_opaque_worker =
      base::FeatureList::IsEnabled(
          blink::features::kCSPSandboxedWorkerOpaqueOrigin) &&
      worker_storage_key_.origin().opaque();
  if (is_opaque_worker) {
    if (storage_access_api_status_ == net::StorageAccessApiStatus::kNone) {
      cookie_setting_overrides.Remove(
          net::CookieSettingOverride::kStorageAccessGrantEligible);
      cookie_setting_overrides.Remove(
          net::CookieSettingOverride::kStorageAccessGrantEligibleViaHeader);
    }
    if (!policy_container_host_ ||
        (policy_container_host_->policies().sandbox_flags &
         network::mojom::WebSandboxFlags::kAllowSameSiteNoneCookies) !=
            network::mojom::WebSandboxFlags::kNone) {
      cookie_setting_overrides.Remove(
          net::CookieSettingOverride::kAllowSameSiteNoneCookiesInSandbox);
    }
  }

  // Use the creator's origin for `factory_params` to allow the worker to
  // perform fetches that use the "Outside Settings" origin as the initiator
  // (e.g., static imports in module workers).
  const bool is_pdf = ancestor_render_frame_host->GetSiteInstance()->IsPdf() ||
                      ancestor_render_frame_host->GetProcess()->IsPdf() ||
                      worker_process_host_->IsPdf();
  network::mojom::URLLoaderFactoryParamsPtr factory_params =
      URLLoaderFactoryParamsHelper::CreateForFrame(
          ancestor_render_frame_host, creator_origin_, isolation_info_,
          worker_client_security_state_->Clone(), std::move(coep_reporter),
          std::move(dip_reporter), worker_process_host_,
          !is_pdf && ancestor_render_frame_host->IsFeatureEnabled(
                         network::mojom::PermissionsPolicyFeature::
                             kPrivateStateTokenIssuance)
              ? network::mojom::TrustTokenOperationPolicyVerdict::
                    kPotentiallyPermit
              : network::mojom::TrustTokenOperationPolicyVerdict::kForbid,
          !is_pdf && ancestor_render_frame_host->IsFeatureEnabled(
                         network::mojom::PermissionsPolicyFeature::
                             kTrustTokenRedemption)
              ? network::mojom::TrustTokenOperationPolicyVerdict::
                    kPotentiallyPermit
              : network::mojom::TrustTokenOperationPolicyVerdict::kForbid,
          cookie_setting_overrides, network_restrictions_id_,
          /*renderer_accessible_http_cache_write_enabled=*/false,
          "DedicatedWorkerHost::CreateNetworkFactoryForSubresources",
          GetWorkerStorageKey());
  // Worker subresources are not outermost-main-frame requests even when their
  // creator frame is outermost.
  factory_params->is_outermost_main_frame = false;
  // The DevTools target of this worker owns the network conditions that
  // DevTools emulates for the worker's requests.
  factory_params->devtools_throttling_profile_id = GetDevToolsToken().value();
  if (is_opaque_worker) {
    factory_params->require_cross_site_request_for_cookies = true;
    if (policy_container_host_ &&
        IsSandboxedToOpaqueOrigin(policy_container_host_->policies()) &&
        !base::CommandLine::ForCurrentProcess()->HasSwitch(
            switches::kDisableWebSecurity)) {
      factory_params->disable_web_security = false;
      factory_params->is_orb_enabled = true;
    }
  }

  RenderFrameHost* frame = nullptr;
  if (base::FeatureList::IsEnabled(
          blink::features::kUseAncestorRenderFrameForWorker)) {
    frame = ancestor_render_frame_host;
  }

  return url_loader_factory::CreatePendingRemote(
      ContentBrowserClient::URLLoaderFactoryType::kWorkerSubResource,
      url_loader_factory::TerminalParams::ForNetworkContext(
          worker_process_host_->GetStoragePartition()->GetNetworkContext(),
          std::move(factory_params),
          url_loader_factory::HeaderClientOption::kAllow,
          url_loader_factory::FactoryOverrideOption::kAllow),
      // Use the worker's own origin for `ContentClientParams` so that the
      // browser process (specifically `ContentBrowserClient`) correctly
      // identifies the worker's origin for security checks and storage
      // partitioning.
      url_loader_factory::ContentClientParams(
          worker_process_host_->GetBrowserContext(), frame,
          worker_process_host_->GetDeprecatedID(),
          GetWorkerStorageKey().origin(), isolation_info_,
          ukm::SourceIdObj::FromInt64(
              ancestor_render_frame_host->GetPageUkmSourceId()),
          bypass_redirect_checks),
      devtools_instrumentation::WillCreateURLLoaderFactoryParams::ForFrame(
          ancestor_render_frame_host));
}

// [spec]
// https://html.spec.whatwg.org/C/#check-a-global-object's-embedder-policy
bool DedicatedWorkerHost::CheckCOEP() {
  CHECK(final_response_url_, base::NotFatalUntil::M160);

  if (!creator_coep_reporter_) {
    return false;
  }

  const network::CrossOriginEmbedderPolicy&
      creator_cross_origin_embedder_policy =
          creator_client_security_state_->cross_origin_embedder_policy;
  const network::CrossOriginEmbedderPolicy&
      worker_cross_origin_embedder_policy = cross_origin_embedder_policy();

  // [spec]: 4. If ownerPolicy's report-only value is "require-corp" or
  // "credentialless" and policy's value is "unsafe-none", then queue a
  // cross-origin embedder policy inheritance violation with response, "worker
  // initialization", owner's policy's report only reporting endpoint,
  // "reporting", and owner.
  if (network::CompatibleWithCrossOriginIsolated(
          creator_cross_origin_embedder_policy.report_only_value) &&
      !network::CompatibleWithCrossOriginIsolated(
          worker_cross_origin_embedder_policy.value)) {
    creator_coep_reporter_->QueueWorkerInitializationReport(
        final_response_url_.value(),
        /*report_only=*/true);
  }

  // [spec]: 5. If ownerPolicy's value is "unsafe-none" or policy's value is
  // "require-corp" or "credentialless", then return true.
  if (!network::CompatibleWithCrossOriginIsolated(
          creator_cross_origin_embedder_policy.value) ||
      network::CompatibleWithCrossOriginIsolated(
          worker_cross_origin_embedder_policy.value)) {
    return true;
  }

  // [spec]: 6. Queue a cross-origin embedder policy inheritance violation with
  // response, "worker initialization", owner's policy's reporting endpoint,
  // "enforce", and owner.
  creator_coep_reporter_->QueueWorkerInitializationReport(
      final_response_url_.value(),
      /*report_only=*/false);

  // [spec]: 7. Return false.
  return false;
}

void DedicatedWorkerHost::UpdateIsolationInfoAndStorageAccessForOpaqueOrigin() {
  CHECK(worker_storage_key_.origin().opaque());
  if (!isolation_info_.IsEmpty()) {
    isolation_info_ = net::IsolationInfo::Create(
        net::IsolationInfo::RequestType::kOther,
        *isolation_info_.top_frame_origin(), worker_storage_key_.origin(),
        net::SiteForCookies(), isolation_info_.nonce(),
        isolation_info_.GetNetworkIsolationPartition(),
        isolation_info_.frame_ancestor_relation().has_value()
            ? std::optional(
                  net::IsolationInfo::FrameAncestorRelation::kCrossSite)
            : std::nullopt);
  }
  storage_access_api_status_ = net::StorageAccessApiStatus::kNone;
}

#if !BUILDFLAG(IS_ANDROID)
void DedicatedWorkerHost::CreateDirectSocketsService(
    mojo::PendingReceiver<blink::mojom::DirectSocketsService> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  if (!worker_client_security_state_) {
    return;
  }
  if (base::FeatureList::IsEnabled(
          blink::features::kCSPSandboxedWorkerOpaqueOrigin) &&
      GetWorkerStorageKey().origin().opaque()) {
    broker_receiver_.ReportBadMessage(
        "Direct Sockets is not allowed for opaque-origin dedicated workers.");
    return;
  }
  RenderFrameHostImpl* ancestor_render_frame_host =
      GetAncestorRenderFrameHost();
  // The ancestor frame may have already been closed. In that case, the worker
  // will soon be terminated too, so abort the connection.
  if (!ancestor_render_frame_host) {
    return;
  }

  DirectSocketsServiceImpl::CreateForFrame(ancestor_render_frame_host,
                                           std::move(receiver));
}
#endif

void DedicatedWorkerHost::CreateWebUsbService(
    mojo::PendingReceiver<blink::mojom::WebUsbService> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  RenderFrameHostImpl* ancestor_render_frame_host =
      GetAncestorRenderFrameHost();
  // The ancestor frame may have already been closed. In that case, the worker
  // will soon be terminated too, so abort the connection.
  if (!ancestor_render_frame_host) {
    return;
  }

  ancestor_render_frame_host->CreateWebUsbService(std::move(receiver));
}

void DedicatedWorkerHost::CreateOneShotSyncService(
    mojo::PendingReceiver<blink::mojom::OneShotBackgroundSyncService>
        receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  one_shot_background_sync_services_.Add(
      std::make_unique<OneShotBackgroundSyncServiceImpl>(
          GetStoragePartitionImpl()->GetBackgroundSyncContext(),
          GetWorkerStorageKey(), GetProcessHost(), ancestor_document_),
      std::move(receiver));
}

void DedicatedWorkerHost::CreatePeriodicSyncService(
    mojo::PendingReceiver<blink::mojom::PeriodicBackgroundSyncService>
        receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  periodic_background_sync_services_.Add(
      std::make_unique<PeriodicBackgroundSyncServiceImpl>(
          GetStoragePartitionImpl()->GetBackgroundSyncContext(),
          GetWorkerStorageKey(), GetProcessHost(), ancestor_document_),
      std::move(receiver));
}

void DedicatedWorkerHost::CreateWebSocketConnector(
    mojo::PendingReceiver<blink::mojom::WebSocketConnector> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  RenderFrameHostImpl* ancestor_render_frame_host =
      GetAncestorRenderFrameHost();
  if (!ancestor_render_frame_host) {
    // The ancestor frame may have already been closed. In that case, the worker
    // will soon be terminated too, so abort the connection.
    receiver.ResetWithReason(0, "The parent frame has already been gone.");
    return;
  }
  if (!worker_client_security_state_) {
    receiver.ResetWithReason(0, "The worker script has not loaded yet.");
    return;
  }
  // TODO(crbug.com/379869738) Remove GetUnsafeValue.
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<WebSocketConnectorImpl>(
          ancestor_render_frame_host->GetGlobalId(), ancestor_document_,
          GetWorkerStorageKey().origin(),
          base::FeatureList::IsEnabled(
              blink::features::kCSPSandboxedWorkerOpaqueOrigin)
              ? isolation_info_
              : ancestor_render_frame_host->GetIsolationInfoForSubresources(),
          worker_client_security_state_->Clone(), storage_access_api_status_,
          network_restrictions_id_, GetDevToolsToken().value()),
      std::move(receiver));
}

void DedicatedWorkerHost::CreateWebTransportConnector(
    mojo::PendingReceiver<blink::mojom::WebTransportConnector> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  RenderFrameHostImpl* ancestor_render_frame_host =
      GetAncestorRenderFrameHost();
  if (!ancestor_render_frame_host) {
    // The ancestor frame may have already been closed. In that case, the worker
    // will soon be terminated too, so abort the connection.
    receiver.ResetWithReason(0, "The parent frame has already been gone.");
    return;
  }
  if (!worker_client_security_state_) {
    receiver.ResetWithReason(0, "The worker script has not loaded yet.");
    return;
  }
  // The DevTools target of this worker owns the network conditions of
  // its requests, as for the subresource factory of the worker.
  const base::UnguessableToken devtools_token = GetDevToolsToken().value();
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<WebTransportConnectorImpl>(
          worker_process_host_->GetDeprecatedID(),
          ancestor_render_frame_host->GetWeakPtr(), ancestor_document_,
          GetWorkerStorageKey().origin(),
          isolation_info_.network_anonymization_key(),
          worker_client_security_state_->Clone(), network_restrictions_id_,
          devtools_token),
      std::move(receiver));
}

void DedicatedWorkerHost::CreateWakeLockService(
    mojo::PendingReceiver<blink::mojom::WakeLockService> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  // Unconditionally disallow wake locks from workers until
  // WakeLockPermissionContext has been updated to no longer force the
  // permission to "denied" and WakeLockServiceImpl checks permissions on
  // every request.
  return;
}

void DedicatedWorkerHost::BindCacheStorage(
    mojo::PendingReceiver<blink::mojom::CacheStorage> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  BindCacheStorageInternal(
      std::move(receiver),
      storage::BucketLocator::ForDefaultBucket(GetWorkerStorageKey()));
}

void DedicatedWorkerHost::CreateNestedDedicatedWorker(
    mojo::PendingReceiver<blink::mojom::DedicatedWorkerHostFactory> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  RenderFrameHost* ancestor_render_frame_host =
      ancestor_document_.AsRenderFrameHostIfValid();
  if (!ancestor_render_frame_host) {
    // The ancestor frame may have already been closed. In that case, the worker
    // will soon be terminated too, so abort the connection.
    return;
  }

  // Disallow creating a nested worker if the ancestor document has become
  // inactive (e.g. entered the back/forward cache), as a newly created worker
  // would not be paused.
  if (ancestor_render_frame_host->IsInactiveAndDisallowActivation(
          DisallowActivationReasonId::kCreateDedicatedWorker)) {
    return;
  }

  base::WeakPtr<CrossOriginEmbedderPolicyReporter> creator_coep_reporter =
      GetWorkerCoepReporter();

  blink::StorageKey creator_storage_key_for_nested_worker =
      GetWorkerStorageKey();
  // Nested workers of a CSP-sandboxed worker inherit its opaque origin. This
  // is not behind kServiceWorkerDropHandleForCSPSandboxedWorker because it
  // determines the nested worker's StorageKey, not just its service worker
  // eligibility.
  if (IsSandboxedToOpaqueOrigin(policy_container_host_->policies()) &&
      !creator_storage_key_for_nested_worker.origin().opaque()) {
    if (!nested_worker_storage_key_for_sandbox_) {
      nested_worker_storage_key_for_sandbox_ =
          creator_storage_key_for_nested_worker.WithOrigin(
              creator_storage_key_for_nested_worker.origin()
                  .DeriveNewOpaqueOrigin());
    }
    creator_storage_key_for_nested_worker =
        *nested_worker_storage_key_for_sandbox_;
  }

  DedicatedWorkerHostFactoryImpl::Create(
      *ancestor_render_frame_host, std::move(receiver),
      worker_process_host_->GetID(), /*creator=*/token_, ancestor_document_,
      creator_storage_key_for_nested_worker, isolation_info_,
      worker_client_security_state_->Clone(),
      policy_container_host_->policies(), creator_coep_reporter,
      network_restrictions_id_);
}

void DedicatedWorkerHost::CreateIdleManager(
    mojo::PendingReceiver<blink::mojom::IdleManager> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  RenderFrameHostImpl* ancestor_render_frame_host =
      GetAncestorRenderFrameHost();
  if (!ancestor_render_frame_host) {
    // The ancestor frame may have already been closed. In that case, the worker
    // will soon be terminated too, so abort the connection.
    return;
  }

  ancestor_render_frame_host->BindIdleManager(std::move(receiver));
}

void DedicatedWorkerHost::CreateBroadcastChannelProvider(
    mojo::PendingReceiver<blink::mojom::BroadcastChannelProvider> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

  auto* storage_partition_impl = GetStoragePartitionImpl();

  auto* broadcast_channel_service =
      storage_partition_impl->GetBroadcastChannelService();
  broadcast_channel_service->AddReceiver(
      std::make_unique<BroadcastChannelProvider>(broadcast_channel_service,
                                                 GetWorkerStorageKey()),
      std::move(receiver));
}

bool DedicatedWorkerHost::WasStorageAccessGranted() {
  switch (storage_access_api_status_) {
    case net::StorageAccessApiStatus::kAccessViaAPI:
      return true;
    case net::StorageAccessApiStatus::kNone:
      return false;
  }
}

void DedicatedWorkerHost::CreateBlobUrlStoreProvider(
    mojo::PendingReceiver<blink::mojom::BlobURLStore> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  auto* storage_partition_impl = GetStoragePartitionImpl();

  storage_partition_impl->GetBlobUrlRegistry()->AddReceiver(
      GetWorkerStorageKey(), renderer_origin_,
      GetProcessHost()->GetDeprecatedID(), std::move(receiver),
      /*context_type_for_debugging=*/"Dedicated Worker",
      base::BindRepeating(
          [](base::WeakPtr<DedicatedWorkerHost> host) -> std::string {
            if (!host) {
              return "destroyed DedicatedWorkerHost";
            }
            return host->GetWorkerStorageKey().GetDebugString();
          },
          weak_factory_.GetWeakPtr()),
      base::BindRepeating(
          [](base::WeakPtr<DedicatedWorkerHost> host) -> bool {
            if (!host) {
              return false;
            }
            return host->WasStorageAccessGranted();
          },
          weak_factory_.GetWeakPtr()),
      !(GetContentClient()->browser()->IsBlobUrlPartitioningEnabled(
          GetProcessHost()->GetBrowserContext())),
      (!base::FeatureList::IsEnabled(
           blink::features::kDataUrlWorkerOpaqueOrigin) &&
       renderer_origin_.opaque())
          ? storage::BlobURLValidityCheckBehavior::
                ALLOW_OPAQUE_ORIGIN_STORAGE_KEY_MISMATCH
          : storage::BlobURLValidityCheckBehavior::DEFAULT);
}

void DedicatedWorkerHost::CreateCodeCacheHost(
    mojo::PendingReceiver<blink::mojom::CodeCacheHost> receiver) {
  // Create a new CodeCacheHostImpl and bind it to the given receiver.
  RenderProcessHost* rph = GetProcessHost();
  code_cache_host_receivers_.Add(rph->GetID(),
                                 isolation_info_.network_isolation_key(),
                                 GetWorkerStorageKey(), std::move(receiver));
}

void DedicatedWorkerHost::BindSerialService(
    mojo::PendingReceiver<blink::mojom::SerialService> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  RenderFrameHostImpl* ancestor_render_frame_host =
      GetAncestorRenderFrameHost();
  if (!ancestor_render_frame_host) {
    // The ancestor frame may have already been closed. In that case, the worker
    // will soon be terminated too, so abort the connection.
    return;
  }

  ancestor_render_frame_host->BindSerialService(std::move(receiver));
}

void DedicatedWorkerHost::BindHidService(
    mojo::PendingReceiver<blink::mojom::HidService> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  RenderFrameHostImpl* ancestor_render_frame_host =
      GetAncestorRenderFrameHost();
  // The ancestor frame may have already been closed. In that case, the worker
  // will soon be terminated too, so abort the connection.
  if (!ancestor_render_frame_host) {
    return;
  }

  ancestor_render_frame_host->GetHidService(std::move(receiver));
}

void DedicatedWorkerHost::CreateBucketManagerHost(
    mojo::PendingReceiver<blink::mojom::BucketManagerHost> receiver) {
  GetProcessHost()->BindBucketManagerHost(GetWeakPtr(), std::move(receiver));
}

void DedicatedWorkerHost::GetFileSystemAccessManager(
    mojo::PendingReceiver<blink::mojom::FileSystemAccessManager> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  auto* storage_partition_impl = GetStoragePartitionImpl();
  auto* manager = storage_partition_impl->GetFileSystemAccessManager();
  manager->BindReceiver(FileSystemAccessManagerImpl::BindingContext(
                            GetWorkerStorageKey(),
                            // TODO(crbug.com/41473757): Obtain and use a better
                            // URL for workers instead of the origin as source
                            // url. This URL will be used for SafeBrowsing
                            // checks and for the Quarantine Service.
                            GetWorkerStorageKey().origin().GetURL(),
                            GetAncestorRenderFrameHostId(),
                            /*is_worker=*/true),
                        std::move(receiver));
}

#if BUILDFLAG(ENABLE_COMPUTE_PRESSURE)
void DedicatedWorkerHost::BindPressureService(
    mojo::PendingReceiver<blink::mojom::WebPressureManager> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

  if (!network::IsOriginPotentiallyTrustworthy(
          GetWorkerStorageKey().origin())) {
    return;
  }

  // https://www.w3.org/TR/compute-pressure/#policy-control
  auto* ancestor_render_frame_host = GetAncestorRenderFrameHost();
  if (!ancestor_render_frame_host) {
    return;
  }

  if (!ancestor_render_frame_host->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kComputePressure)) {
    ancestor_render_frame_host->AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kWarning,
        "This frame is connected to a Dedicated Worker that has requested "
        "access to the Compute Pressure API. This worker can't access the API "
        "because this frame is not allowed to access this feature due to "
        "Permissions Policy.");
    return;
  }

  if (!pressure_service_) {
    pressure_service_ =
        std::make_unique<PressureServiceForDedicatedWorker>(this);
  }

  pressure_service_->BindReceiver(std::move(receiver));
}
#endif  // BUILDFLAG(ENABLE_COMPUTE_PRESSURE)

void DedicatedWorkerHost::ObserveNetworkServiceCrash(
    StoragePartitionImpl* storage_partition_impl) {
  auto params = network::mojom::URLLoaderFactoryParams::New();
  params->process_id = ToOriginatingProcessId(worker_process_host_->GetID());
  params->debug_tag = "DedicatedWorkerHost::ObserveNetworkServiceCrash";
  params->network_restrictions_id = network_restrictions_id_;
  network_service_connection_error_handler_holder_.reset();
  storage_partition_impl->GetNetworkContext()->CreateURLLoaderFactory(
      network_service_connection_error_handler_holder_
          .BindNewPipeAndPassReceiver(),
      std::move(params));
  network_service_connection_error_handler_holder_.set_disconnect_handler(
      base::BindOnce(&DedicatedWorkerHost::OnNetworkServiceCrash,
                     weak_factory_.GetWeakPtr()));
}

void DedicatedWorkerHost::OnNetworkServiceCrash() {
  CHECK(url_loader_factory::ShouldObserveURLLoaderFactoryDisconnect(),
        base::NotFatalUntil::M160);
  CHECK(subresource_loader_updater_.is_bound(), base::NotFatalUntil::M160);
  CHECK(network_service_connection_error_handler_holder_,
        base::NotFatalUntil::M160);
  CHECK(!network_service_connection_error_handler_holder_.is_connected(),
        base::NotFatalUntil::M160);

  auto* storage_partition_impl = GetStoragePartitionImpl();
  // Start observing Network Service crash again.
  ObserveNetworkServiceCrash(storage_partition_impl);

  UpdateSubresourceLoaderFactories();
}

std::unique_ptr<blink::PendingURLLoaderFactoryBundle>
DedicatedWorkerHost::CreateSubresourceLoaderFactoryBundle(
    RenderFrameHostImpl* ancestor_render_frame_host) {
  auto* storage_partition_impl = GetStoragePartitionImpl();
  // Get a storage domain.
  auto partition_domain =
      ancestor_render_frame_host->GetSiteInstance()->GetPartitionDomain(
          storage_partition_impl);

  // If this is a nested worker, there is no creator frame and
  // |creator_render_frame_host| will be null.
  const content::GlobalRenderFrameHostId* const render_frame_host_id =
      std::get_if<content::GlobalRenderFrameHostId>(&creator_);
  RenderFrameHostImpl* creator_render_frame_host =
      render_frame_host_id ? RenderFrameHostImpl::FromID(*render_frame_host_id)
                           : nullptr;

  return WorkerScriptFetcher::CreateFactoryBundle(
      WorkerScriptFetcher::LoaderType::kSubResource,
      worker_process_host_->GetDeprecatedID(), storage_partition_impl,
      partition_domain, file_url_support_,
      /*filesystem_url_support=*/true, creator_render_frame_host,
      worker_storage_key_, network::mojom::RequestDestination::kWorker);
}

void DedicatedWorkerHost::UpdateSubresourceLoaderFactories() {
  // Ignore DevTools attempts to update loader factories before
  // the main script started loading.
  if (!subresource_loader_updater_.is_bound()) {
    return;
  }

  RenderFrameHostImpl* ancestor_render_frame_host =
      GetAncestorRenderFrameHost();
  if (!ancestor_render_frame_host) {
    return;
  }

  // Recreate the default URLLoaderFactory.
  std::unique_ptr<blink::PendingURLLoaderFactoryBundle>
      subresource_loader_factories =
          CreateSubresourceLoaderFactoryBundle(ancestor_render_frame_host);

  bool bypass_redirect_checks = false;
  subresource_loader_factories->pending_default_factory() =
      CreateNetworkFactoryForSubresources(ancestor_render_frame_host,
                                          &bypass_redirect_checks);
  subresource_loader_factories->set_bypass_redirect_checks(
      bypass_redirect_checks);

  subresource_loader_updater_->UpdateSubresourceLoaderFactories(
      std::move(subresource_loader_factories));
}

void DedicatedWorkerHost::FlushNetworkAndSubresourceLoaderInterfacesForTesting(
    bool do_nothing_if_no_network_service_connection) {
  if (do_nothing_if_no_network_service_connection &&
      !network_service_connection_error_handler_holder_) {
    return;
  }
  CHECK(network_service_connection_error_handler_holder_);
  network_service_connection_error_handler_holder_
      .FlushForTesting();  // IN-TEST

  CHECK(subresource_loader_updater_);
  subresource_loader_updater_.FlushForTesting();  // IN-TEST
}

base::WeakPtr<CrossOriginEmbedderPolicyReporter>
DedicatedWorkerHost::GetWorkerCoepReporter() {
  CHECK(coep_reporter_, base::NotFatalUntil::M160);
  return coep_reporter_->GetWeakPtr();
}

void DedicatedWorkerHost::SetPermissionsPolicyHeader(
    const network::ParsedPermissionsPolicy& permissions_policy_header) {
  if (!base::FeatureList::IsEnabled(
          blink::features::kPermissionsPolicyForDedicatedWorkers)) {
    mojo::ReportBadMessage("DWH_PERMISSIONS_POLICY_DISABLED");
    return;
  }
  if (!final_response_url_) {
    mojo::ReportBadMessage("DWH_PERMISSIONS_POLICY_BEFORE_SCRIPT_LOAD");
    return;
  }
  if (permissions_policy_) {
    mojo::ReportBadMessage("DWH_PERMISSIONS_POLICY_HEADER_ALREADY_SET");
    return;
  }
  permissions_policy_ = network::PermissionsPolicy::CreateFromParentPolicy(
      creator_permissions_policy_.get(),
      final_response_url_->SchemeIsLocal() ? network::ParsedPermissionsPolicy()
                                           : permissions_policy_header,
      allow_parameter_, renderer_origin_,
      network::PermissionsPolicy::IsHeaderlessUrl(*final_response_url_));
  host_receiver_.set_disconnect_handler(base::NullCallback());
  CHECK(pending_broker_receiver_.is_valid());
  broker_receiver_.Bind(std::move(pending_broker_receiver_));
  broker_receiver_.set_disconnect_handler(base::BindOnce(
      &DedicatedWorkerHost::OnMojoDisconnect, base::Unretained(this)));
}

bool DedicatedWorkerHost::IsFeatureEnabled(
    network::mojom::PermissionsPolicyFeature feature) const {
  CHECK(base::FeatureList::IsEnabled(
      blink::features::kPermissionsPolicyForDedicatedWorkers));
  return permissions_policy_ && permissions_policy_->IsFeatureEnabled(feature);
}

void DedicatedWorkerHost::EvictFromBackForwardCache(
    blink::mojom::RendererEvictionReason reason,
    blink::mojom::ScriptSourceLocationPtr source) {
  RenderFrameHostImpl* ancestor_render_frame_host =
      GetAncestorRenderFrameHost();
  if (!ancestor_render_frame_host) {
    // The frame may have already been closed.
    return;
  }
  ancestor_render_frame_host->EvictFromBackForwardCache(std::move(reason),
                                                        std::move(source));
}

void DedicatedWorkerHost::DidChangeBackForwardCacheDisablingFeatures(
    BackForwardCacheBlockingDetails details) {
  RenderFrameHostImpl* ancestor_render_frame_host =
      GetAncestorRenderFrameHost();
  if (!ancestor_render_frame_host) {
    // The frame may have already been closed.
    return;
  }
  bfcache_blocking_details_ = std::move(details);
  ancestor_render_frame_host->MaybeEvictFromBackForwardCache();
}

blink::StorageKey DedicatedWorkerHost::GetBucketStorageKey() {
  return GetWorkerStorageKey();
}

blink::mojom::PermissionStatus DedicatedWorkerHost::GetPermissionStatus(
    blink::PermissionType permission_type) {
  return GetProcessHost()
      ->GetBrowserContext()
      ->GetPermissionController()
      ->GetPermissionStatusForWorker(
          content::PermissionDescriptorUtil::
              CreatePermissionDescriptorForPermissionType(permission_type),
          GetProcessHost(), GetWorkerStorageKey().origin());
}

void DedicatedWorkerHost::BindCacheStorageForBucket(
    const storage::BucketInfo& bucket,
    mojo::PendingReceiver<blink::mojom::CacheStorage> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  BindCacheStorageInternal(std::move(receiver), bucket.ToBucketLocator());
}

void DedicatedWorkerHost::BindCacheStorageInternal(
    mojo::PendingReceiver<blink::mojom::CacheStorage> receiver,
    const storage::BucketLocator& bucket_locator) {
  if (!worker_client_security_state_) {
    return;
  }
  mojo::PendingRemote<network::mojom::CrossOriginEmbedderPolicyReporter>
      coep_reporter;
  if (GetWorkerCoepReporter()) {
    GetWorkerCoepReporter()->Clone(
        coep_reporter.InitWithNewPipeAndPassReceiver());
  }
  mojo::PendingRemote<network::mojom::DocumentIsolationPolicyReporter>
      dip_reporter;
  if (dip_reporter_) {
    dip_reporter_->Clone(dip_reporter.InitWithNewPipeAndPassReceiver());
  }
  worker_process_host_->BindCacheStorage(
      cross_origin_embedder_policy(), std::move(coep_reporter),
      worker_client_security_state_->document_isolation_policy,
      std::move(dip_reporter), bucket_locator, std::move(receiver));
}

void DedicatedWorkerHost::GetSandboxedFileSystemForBucket(
    const storage::BucketInfo& bucket,
    const std::vector<std::string>& directory_path_components,
    blink::mojom::BucketHost::GetDirectoryCallback callback) {
  GetProcessHost()->GetSandboxedFileSystemForBucket(
      bucket.ToBucketLocator(), directory_path_components, std::move(callback));
}

storage::BucketClientInfo DedicatedWorkerHost::GetBucketClientInfo() const {
  const auto* ancestor_rfh = GetAncestorRenderFrameHost();
  return storage::BucketClientInfo{
      worker_process_host_->GetDeprecatedID(), GetToken(),
      ancestor_rfh ? std::optional(ancestor_rfh->GetDocumentToken())
                   : std::nullopt};
}

blink::scheduler::WebSchedulerTrackedFeatures
DedicatedWorkerHost::GetBackForwardCacheDisablingFeatures() const {
  blink::scheduler::WebSchedulerTrackedFeatures features;
  for (auto& details : bfcache_blocking_details_) {
    features.Put(static_cast<blink::scheduler::WebSchedulerTrackedFeature>(
        details->feature));
  }
  return features;
}

const DedicatedWorkerHost::BackForwardCacheBlockingDetails&
DedicatedWorkerHost::GetBackForwardCacheBlockingDetails() const {
  return bfcache_blocking_details_;
}

base::WeakPtr<ServiceWorkerClient>
DedicatedWorkerHost::GetServiceWorkerClient() {
  if (!service_worker_handle_) {
    return nullptr;
  }
  return service_worker_handle_->service_worker_client();
}

mojo::PendingRemote<blink::mojom::BackForwardCacheControllerHost>
DedicatedWorkerHost::BindAndPassRemoteForBackForwardCacheControllerHost() {
  return back_forward_cache_controller_host_receiver_
      .BindNewPipeAndPassRemote();
}

}  // namespace content
