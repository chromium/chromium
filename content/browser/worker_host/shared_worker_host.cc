// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/worker_host/shared_worker_host.h"

#include <algorithm>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "content/browser/broadcast_channel/broadcast_channel_provider.h"
#include "content/browser/broadcast_channel/broadcast_channel_service.h"
#include "content/browser/code_cache/generated_code_cache_context.h"
#include "content/browser/devtools/devtools_instrumentation.h"
#include "content/browser/devtools/shared_worker_devtools_manager.h"
#include "content/browser/file_system_access/file_system_access_manager_impl.h"
#include "content/browser/loader/url_loader_factory_utils.h"
#include "content/browser/network/cross_origin_embedder_policy_reporter.h"
#include "content/browser/process_lock.h"
#include "content/browser/renderer_host/code_cache_host_impl.h"
#include "content/browser/renderer_host/local_network_access_util.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_preferences_util.h"
#include "content/browser/security/dip/document_isolation_policy_reporter.h"
#include "content/browser/service_worker/service_worker_client.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_main_resource_handle.h"
#include "content/browser/storage_partition_impl.h"
#include "content/browser/url_loader_factory_params_helper.h"
#include "content/browser/websockets/websocket_connector_impl.h"
#include "content/browser/webtransport/web_transport_connector_impl.h"
#include "content/browser/worker_host/shared_worker_content_settings_proxy_impl.h"
#include "content/browser/worker_host/shared_worker_service_impl.h"
#include "content/browser/worker_host/worker_script_fetcher.h"
#include "content/browser/worker_host/worker_util.h"
#include "content/common/features.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_descriptor_util.h"
#include "content/public/browser/service_worker_context.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/common/child_process_id_util.h"
#include "content/public/common/content_client.h"
#include "net/base/isolation_info.h"
#include "net/base/schemeful_site.h"
#include "net/cookies/site_for_cookies.h"
#include "net/storage_access_api/status.h"
#include "services/metrics/public/cpp/delegating_ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/cross_origin_embedder_policy.h"
#include "services/network/public/cpp/document_isolation_policy.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "services/network/public/mojom/client_security_state.mojom-shared.h"
#include "services/network/public/mojom/ip_address_space.mojom-shared.h"
#include "storage/browser/blob/blob_url_store_impl.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/loader/url_loader_factory_bundle.h"
#include "third_party/blink/public/common/messaging/message_port_channel.h"
#include "third_party/blink/public/common/renderer_preferences/renderer_preferences.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom.h"
#include "third_party/blink/public/mojom/renderer_preference_watcher.mojom.h"
#include "third_party/blink/public/mojom/storage_key/ancestor_chain_bit.mojom.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom.h"
#include "third_party/blink/public/mojom/worker/shared_worker_exception_details.mojom.h"
#include "third_party/blink/public/mojom/worker/shared_worker_info.mojom.h"
#include "third_party/blink/public/mojom/worker/worker_content_settings_proxy.mojom.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "base/location.h"
#include "base/logging.h"
#include "base/process/process.h"
#include "base/process/process_handle.h"
#include "content/browser/site_instance_impl.h"
#include "content/public/common/url_constants.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace {

// TODO(crbug.com/400473072): revisit the duration.
// Also, we may want to use the same constant we use for service workers.
// Current value come from `ServiceWorkerVersion::kRequestTimeout`.
constexpr base::TimeDelta kSharedWorkerDestructionDelay = base::Minutes(5);

#if BUILDFLAG(IS_CHROMEOS)
// TODO(crbug.com/589433673): Remove once SharedWorker startup stalls are
// resolved.
constexpr base::TimeDelta kStartupWatchdogTimeout = base::Seconds(10);

// Scope the temporary watchdog to internal WebUI SharedWorkers so slow web
// workers cannot spam UI-thread warnings or log visited web origins.
bool ShouldEnableStartupWatchdog(
    const content::SharedWorkerInstance& instance) {
  const url::Origin& origin = instance.worker_storage_key().origin();
  return (instance.url().SchemeIs(content::kChromeUIScheme) ||
          instance.url().SchemeIs(content::kChromeUIUntrustedScheme)) &&
         (origin.scheme() == content::kChromeUIScheme ||
          origin.scheme() == content::kChromeUIUntrustedScheme);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(SharedWorkerHostDestructionSource)
enum class SharedWorkerHostDestructionSource {
  kUnknown = 0,
  kOnContextClosed = 1,
  kRenderProcessHostDestroyed = 2,
  kNoClients = 3,
  kWorkerConnectionLost = 4,
  kMaxValue = kWorkerConnectionLost,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/content/enums.xml:SharedWorkerHostDestructionSource)

void RecordDestructionSource(SharedWorkerHostDestructionSource source) {
  base::UmaHistogramEnumeration("Content.SharedWorker.Host.DestructionSource",
                                source);
}

bool ComputeShouldRestrictCreatorOriginForProcess(
    const content::SharedWorkerInstance& instance,
    content::RenderProcessHost* process_host) {
  const std::optional<url::Origin> effective_creator_origin =
      content::GetNonOpaqueOrPrecursorOrigin(
          instance.creator_storage_key().origin());
  if (!effective_creator_origin.has_value() ||
      !base::FeatureList::IsEnabled(
          content::kSharedWorkerSiteInstanceFromCreatorOrigin)) {
    return false;
  }
  return !content::CanWorkerProcessHostOrigin(process_host,
                                              *effective_creator_origin);
}

blink::StorageKey ComputeRestrictedWorkerStorageKey(
    const content::SharedWorkerInstance& instance,
    content::RenderProcessHost* process_host) {
  const url::Origin script_origin = url::Origin::Create(instance.url());
  const url::Origin effective_origin =
      (!script_origin.opaque() &&
       content::CanWorkerProcessHostOrigin(process_host, script_origin))
          ? script_origin
          : url::Origin();
  if (const auto& nonce = instance.creator_storage_key().nonce()) {
    return blink::StorageKey::CreateWithNonce(effective_origin, *nonce);
  }
  if (!effective_origin.opaque()) {
    return blink::StorageKey::Create(
        effective_origin, net::SchemefulSite(effective_origin),
        blink::mojom::AncestorChainBit::kCrossSite);
  }
  return blink::StorageKey::CreateFirstParty(effective_origin);
}

}  // namespace

namespace content {

// RAII helper class for talking to SharedWorkerDevToolsManager.
class SharedWorkerHost::ScopedDevToolsHandle {
 public:
  explicit ScopedDevToolsHandle(SharedWorkerHost* owner) : owner_(owner) {
    SharedWorkerDevToolsManager::GetInstance()->WorkerCreated(
        owner, &pause_on_start_, &dev_tools_token_);
  }

  ScopedDevToolsHandle(const ScopedDevToolsHandle&) = delete;
  ScopedDevToolsHandle& operator=(const ScopedDevToolsHandle&) = delete;

  ~ScopedDevToolsHandle() {
    SharedWorkerDevToolsManager::GetInstance()->WorkerDestroyed(owner_);
  }

  void WorkerReadyForInspection(
      mojo::PendingRemote<blink::mojom::DevToolsAgent> agent_remote,
      mojo::PendingReceiver<blink::mojom::DevToolsAgentHost>
          agent_host_receiver) {
    SharedWorkerDevToolsManager::GetInstance()->WorkerReadyForInspection(
        owner_, std::move(agent_remote), std::move(agent_host_receiver));
  }

  bool pause_on_start() const { return pause_on_start_; }

  const base::UnguessableToken& dev_tools_token() const {
    return dev_tools_token_;
  }

 private:
  raw_ptr<SharedWorkerHost> owner_;

  // Indicates if the worker should be paused when it is started. This is set
  // when a dev tools agent host already exists for that shared worker, which
  // happens when a shared worker is restarted while it is being debugged.
  bool pause_on_start_;

  base::UnguessableToken dev_tools_token_;
};

class SharedWorkerHost::ScopedProcessHostRef {
 public:
  explicit ScopedProcessHostRef(RenderProcessHost* render_process_host)
      : render_process_host_(render_process_host) {
    if (!render_process_host_->AreRefCountsDisabled()) {
      render_process_host_->IncrementWorkerRefCount();
    }
  }

  ~ScopedProcessHostRef() {
    if (!render_process_host_->AreRefCountsDisabled()) {
      render_process_host_->DecrementWorkerRefCount();
    }
  }

  ScopedProcessHostRef(const ScopedProcessHostRef& other) = delete;

 private:
  const raw_ptr<RenderProcessHost> render_process_host_;
};

SharedWorkerHost::SharedWorkerHost(
    SharedWorkerServiceImpl* service,
    const SharedWorkerInstance& instance,
    scoped_refptr<SiteInstanceImpl> site_instance,
    std::vector<network::mojom::ContentSecurityPolicyPtr>
        content_security_policies,
    scoped_refptr<PolicyContainerHost> creator_policy_container_host,
    net::StorageAccessApiStatus storage_access_api_status,
    base::flat_set<url::Origin> creator_cos_scope_ceiling,
    WeakDocumentPtr creator_document)
    : service_(service),
      token_(blink::SharedWorkerToken()),
      instance_(instance),
      restrict_creator_origin_for_process_(
          ComputeShouldRestrictCreatorOriginForProcess(
              instance_,
              site_instance->GetProcess())),
      worker_storage_key_(
          restrict_creator_origin_for_process_
              ? ComputeRestrictedWorkerStorageKey(instance_,
                                                  site_instance->GetProcess())
              : instance_.worker_storage_key()),
      renderer_origin_(restrict_creator_origin_for_process_
                           ? worker_storage_key_.origin()
                           : instance_.renderer_origin()),
      content_security_policies_(std::move(content_security_policies)),
      site_instance_(std::move(site_instance)),
      scoped_process_host_ref_(
          std::make_unique<ScopedProcessHostRef>(site_instance_->GetProcess())),
      next_connection_request_id_(1),
      devtools_handle_(std::make_unique<ScopedDevToolsHandle>(this)),
      code_cache_host_receivers_(GetProcessHost()
                                     ->GetStoragePartition()
                                     ->GetGeneratedCodeCacheContext()),
      ukm_source_id_(ukm::ConvertToSourceId(ukm::AssignNewSourceId(),
                                            ukm::SourceIdType::WORKER_ID)),
      reporting_source_(base::UnguessableToken::Create()),
      creator_policy_container_host_(std::move(creator_policy_container_host)),
      creator_cos_scope_ceiling_(std::move(creator_cos_scope_ceiling)),
      creator_document_(std::move(creator_document)),
      network_restrictions_id_(base::UnguessableToken::Create()),
      storage_access_api_status_(storage_access_api_status) {
  CHECK(GetProcessHost(), base::NotFatalUntil::M160);
  CHECK(GetProcessHost()->IsInitializedAndNotDead(), base::NotFatalUntil::M160);
  CHECK(creator_policy_container_host_);

  if (base::FeatureList::IsEnabled(
          blink::features::kCSPSandboxedWorkerOpaqueOrigin) &&
      (worker_storage_key_.origin().opaque() || renderer_origin_.opaque())) {
    storage_access_api_status_ = net::StorageAccessApiStatus::kNone;
  }

  GetProcessHost()->AddObserver(this);

  // Set up the worker pending receiver. This is needed first in either
  // AddClient() or Start(). AddClient() can sometimes be called before Start()
  // when two clients call new SharedWorker() at around the same time.
  worker_receiver_ = worker_.BindNewPipeAndPassReceiver();

  service_->NotifyWorkerCreated(token_, GetProcessHost()->GetID(),
                                instance_.worker_storage_key().origin(),
                                devtools_handle_->dev_tools_token());

#if BUILDFLAG(IS_CHROMEOS)
  rph_ready_at_ctor_ = GetProcessHost()->IsReady();
  if (ShouldEnableStartupWatchdog(instance_)) {
    startup_watchdog_timer_.Start(FROM_HERE, kStartupWatchdogTimeout, this,
                                  &SharedWorkerHost::OnStartupWatchdogExpired);
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
}

SharedWorkerHost::~SharedWorkerHost() {
  if (started_) {
    // Attempt to notify the worker before disconnecting.
    if (worker_) {
      worker_->Terminate();
    }
  } else {
    // Tell clients that this worker failed to start.
    for (const ClientInfo& info : clients_) {
      info.client->OnScriptLoadFailed(/*error_message=*/"");
    }
  }

  if (auto* lock_manager = GetStoragePartitionImpl()->GetLockManager()) {
    lock_manager->RemoveLockObserver(token().value());
  }

  if (site_instance_->HasProcess()) {
    // Send any final reports and allow the reporting configuration to be
    // removed.
    // Note that the RenderProcessHost and the associated StoragePartition
    // outlives `this`.
    GetProcessHost()
        ->GetStoragePartition()
        ->GetNetworkContext()
        ->SendReportsAndRemoveSource(reporting_source_);

    GetProcessHost()->RemoveObserver(this);

    GetStoragePartitionImpl()->ClearNetworkRestrictionsAfterDelay({
        network_restrictions_id_,
    });
  }

  // Notify the service that each client still connected will be removed and
  // that the worker will terminate.
  for (const auto& client : clients_) {
    service_->NotifyClientRemoved(token_, client.render_frame_host_id);
  }
  service_->NotifyBeforeWorkerDestroyed(token_);
}

RenderProcessHost* SharedWorkerHost::GetProcessHost() const {
  CHECK(site_instance_->HasProcess(), base::NotFatalUntil::M160);
  return site_instance_->GetProcess();
}

void SharedWorkerHost::Start(
    mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory,
    blink::mojom::FetchClientSettingsObjectPtr
        outside_fetch_client_settings_object,
    mojo::PendingRemote<blink::mojom::OutsideContextCSPViolationReporter>
        outside_settings_reporter,
    ContentBrowserClient* client,
    WorkerScriptFetcherResult result) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(!started_, base::NotFatalUntil::M160);
  CHECK(result.main_script_load_params, base::NotFatalUntil::M160);
  CHECK(result.subresource_loader_factories, base::NotFatalUntil::M160);
  CHECK(!result.subresource_loader_factories->pending_default_factory(),
        base::NotFatalUntil::M160);

  started_ = true;
#if BUILDFLAG(IS_CHROMEOS)
  rph_ready_at_start_ = GetProcessHost()->IsReady();
  if (ShouldEnableStartupWatchdog(instance_)) {
    // Re-arm the watchdog so post-`Start()` worker initialization gets a full
    // timeout window separate from the pre-`Start()` script fetch.
    startup_watchdog_timer_.Start(FROM_HERE, kStartupWatchdogTimeout, this,
                                  &SharedWorkerHost::OnStartupWatchdogExpired);
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
  final_response_url_ = result.final_response_url;

  // `network::mojom::ClientSecurityState` contains a worker-relevant subset of
  // the policy container. https://crbug.com/1177199 tracks using
  // `PolicyContainerPolicies` for workers instead.
  //
  // https://html.spec.whatwg.org/C/#initialize-worker-policy-container
  worker_client_security_state_ = network::mojom::ClientSecurityState::New();
  scoped_refptr<PolicyContainerHost> policy_container_host;
  const bool had_initial_opaque_storage_key =
      worker_storage_key_.origin().opaque();
  bool did_update_storage_key_for_csp_sandbox = false;
  const auto maybe_update_for_csp_sandbox =
      [this, &did_update_storage_key_for_csp_sandbox](
          const PolicyContainerHost* policy_container) {
        // A worker sandboxed without `allow-same-origin` has an opaque origin.
        // Update the browser-side worker storage key and renderer origin to
        // match.
        if (!policy_container ||
            !IsSandboxedToOpaqueOrigin(policy_container->policies())) {
          return;
        }
        if (base::FeatureList::IsEnabled(
                blink::features::kCSPSandboxedWorkerOpaqueOrigin)) {
          is_csp_sandboxed_to_opaque_origin_ = true;
          storage_access_api_status_ = net::StorageAccessApiStatus::kNone;
          if (!worker_storage_key_.origin().opaque()) {
            worker_storage_key_ = DeriveOpaqueStorageKey(worker_storage_key_);
            renderer_origin_ = worker_storage_key_.origin();
            did_update_storage_key_for_csp_sandbox = true;
          }
        }
      };

  if (result.final_response_url.SchemeIsLocal()) {
    // TODO(crbug.com/40053797): Inherit from the file creator instead
    // once creator policies are persisted through the filesystem store.
    worker_client_security_state_ =
        DeriveClientSecurityState(creator_policy_container_host_->policies(),
                                  LocalNetworkAccessRequestContext::kWorker);
    policy_container_host = creator_policy_container_host_;
    maybe_update_for_csp_sandbox(policy_container_host.get());
  } else {
    CHECK(result.main_script_load_params->response_head);

    if (SiteIsolationPolicy::ShouldUrlUseApplicationIsolationLevel(
            GetProcessHost()->GetBrowserContext(), result.final_response_url)) {
      GetContentClient()->browser()->EnsureRequiredHeadersForIsolatedApp(
          GetProcessHost()->GetBrowserContext(), result.final_response_url,
          result.main_script_load_params->response_head.get(),
          /*frame_tree_node=*/std::nullopt);
    }

    PolicyContainerPolicies policies =
        std::move(result.policy_container_policies);

    // A worker context can only be secure if its creator also is.
    if (!creator_policy_container_host_->policies().is_web_secure_context) {
      policies.is_web_secure_context = false;
    }

    policies.ip_address_space = CalculateIPAddressSpace(
        result.final_response_url,
        result.main_script_load_params->response_head.get(),
        GetContentClient()->browser());

    worker_client_security_state_ = DeriveClientSecurityState(
        policies, LocalNetworkAccessRequestContext::kWorker);

    policy_container_host =
        base::MakeRefCounted<PolicyContainerHost>(std::move(policies));
    maybe_update_for_csp_sandbox(policy_container_host.get());

    // Check for policy overrides on LNA. For shared workers, we apply
    // policy overrides based on the worker's effective origin.
    // TODO(crbug.com/452389539): Centralize these policy overrides.
    BrowserContext* context = GetProcessHost()->GetBrowserContext();
    url::Origin origin = GetWorkerStorageKey().origin();
    ContentBrowserClient::LocalNetworkAccessRequestPolicyOverride
        policy_override = client->ShouldOverrideLocalNetworkAccessRequestPolicy(
            context, origin);
    worker_client_security_state_->local_network_access_request_policy =
        OverrideLocalNetworkAccessPolicy(
            worker_client_security_state_->local_network_access_request_policy,
            policy_override);

    if (result.main_script_load_params->response_head->parsed_headers) {
      worker_client_security_state_->cross_origin_embedder_policy =
          result.main_script_load_params->response_head->parsed_headers
              ->cross_origin_embedder_policy;
    }

    switch (worker_client_security_state_->cross_origin_embedder_policy.value) {
      case network::mojom::CrossOriginEmbedderPolicyValue::kNone:
        OnFeatureUsed(blink::mojom::WebFeature::kCoepNoneSharedWorker);
        break;
      case network::mojom::CrossOriginEmbedderPolicyValue::kCredentialless:
        OnFeatureUsed(
            blink::mojom::WebFeature::kCoepCredentiallessSharedWorker);
        break;
      case network::mojom::CrossOriginEmbedderPolicyValue::kRequireCorp:
        OnFeatureUsed(blink::mojom::WebFeature::kCoepRequireCorpSharedWorker);
        break;
    }

    auto* storage_partition = GetStoragePartitionImpl();
    // Create a COEP reporter with worker's policy.
    coep_reporter_ = std::make_unique<CrossOriginEmbedderPolicyReporter>(
        storage_partition->GetWeakPtr(), result.final_response_url,
        worker_client_security_state_->cross_origin_embedder_policy
            .reporting_endpoint,
        worker_client_security_state_->cross_origin_embedder_policy
            .report_only_reporting_endpoint,
        GetReportingSource(), GetNetworkAnonymizationKey());

    // Create a DIP reporter with worker's policy.
    dip_reporter_ = std::make_unique<DocumentIsolationPolicyReporter>(
        storage_partition->GetWeakPtr(), result.final_response_url,
        worker_client_security_state_->document_isolation_policy
            .reporting_endpoint,
        worker_client_security_state_->document_isolation_policy
            .report_only_reporting_endpoint,
        GetReportingSource(), GetNetworkAnonymizationKey());
  }

  auto options = blink::mojom::WorkerOptions::New(
      instance_.script_type(), instance_.credentials_mode(), instance_.name());
  blink::mojom::SharedWorkerInfoPtr info(blink::mojom::SharedWorkerInfo::New(
      instance_.url(), std::move(options),
      mojo::Clone(content_security_policies_),
      std::move(outside_fetch_client_settings_object),
      std::move(outside_settings_reporter), instance_.same_site_cookies(),
      instance_.extended_lifetime(), instance_.allow_parameter()));

  auto renderer_preferences = blink::RendererPreferences();
  UpdateRendererPreferencesForWorkerHelper(
      GetProcessHost()->GetBrowserContext(), &renderer_preferences);

  // Create a RendererPreferenceWatcher to observe updates in the preferences.
  mojo::PendingRemote<blink::mojom::RendererPreferenceWatcher> watcher_remote;
  mojo::PendingReceiver<blink::mojom::RendererPreferenceWatcher>
      preference_watcher_receiver =
          watcher_remote.InitWithNewPipeAndPassReceiver();
  GetContentClient()->browser()->RegisterRendererPreferenceWatcher(
      GetProcessHost()->GetBrowserContext(), std::move(watcher_remote));

  // Set up content settings interface.
  mojo::PendingRemote<blink::mojom::WorkerContentSettingsProxy>
      content_settings;
  content_settings_ = std::make_unique<SharedWorkerContentSettingsProxyImpl>(
      instance_.url(), this, content_settings.InitWithNewPipeAndPassReceiver());

  // Set up BrowserInterfaceBroker interface
  mojo::PendingRemote<blink::mojom::BrowserInterfaceBroker>
      browser_interface_broker;
  mojo::PendingReceiver<blink::mojom::BrowserInterfaceBroker> broker_receiver =
      browser_interface_broker.InitWithNewPipeAndPassReceiver();
  if (base::FeatureList::IsEnabled(
          blink::features::kPermissionsPolicyForSharedWorkers)) {
    // Defer binding until `SetPermissionsPolicyHeader()` has initialized
    // `permissions_policy_`, so binders checking `IsFeatureEnabled()` cannot
    // race with header delivery.
    pending_broker_receiver_ = std::move(broker_receiver);
  } else {
    broker_receiver_.Bind(std::move(broker_receiver));
  }

  if (did_update_storage_key_for_csp_sandbox) {
    auto* storage_partition = GetStoragePartitionImpl();
    result.subresource_loader_factories =
        WorkerScriptFetcher::CreateFactoryBundle(
            WorkerScriptFetcher::LoaderType::kSubResource,
            GetProcessHost()->GetDeprecatedID(), storage_partition,
            site_instance_->GetPartitionDomain(storage_partition),
            file_url_support_, /*filesystem_url_support=*/false,
            /*creator_render_frame_host=*/nullptr, worker_storage_key_,
            network::mojom::RequestDestination::kSharedWorker);
  }

  // Set the default factory to the bundle for subresource loading to pass to
  // the renderer.
  bool bypass_redirect_checks = false;
  result.subresource_loader_factories->pending_default_factory() =
      CreateNetworkFactoryForSubresources(&bypass_redirect_checks);
  result.subresource_loader_factories->set_bypass_redirect_checks(
      bypass_redirect_checks);

  // A worker sandboxed without `allow-same-origin`, or created by an
  // opaque-origin context, runs with an opaque origin and must never receive
  // the CacheStorageSideDataWriter for its precursor origin's CacheStorage
  // entry. This is a security fix with no web-observable behavior and is not
  // behind a kill switch.
  const bool is_csp_sandboxed =
      IsSandboxedToOpaqueOrigin(policy_container_host->policies());
  const bool restrict_creator_origin = ShouldRestrictCreatorOriginForProcess();
  const bool has_opaque_storage_key = GetWorkerStorageKey().origin().opaque();
  if ((is_csp_sandboxed || has_opaque_storage_key || restrict_creator_origin) &&
      result.main_script_load_params->response_head) {
    result.main_script_load_params->response_head
        ->cache_storage_side_data_writer.reset();
  }
  // An opaque-origin worker is not eligible to use service workers (mirroring
  // `NavigationRequest::CommitNavigation()`). For a worker that already had an
  // opaque StorageKey before script load (or whose creator origin is
  // restricted for this process), the interceptor never created a
  // ServiceWorkerClient, so dropping the handle is unconditional; only the
  // CSP-sandbox-derived drop is web-observable and guarded by the kill switch.
  if (had_initial_opaque_storage_key || restrict_creator_origin ||
      (is_csp_sandboxed &&
       base::FeatureList::IsEnabled(
           features::kServiceWorkerDropHandleForCSPSandboxedWorker))) {
    service_worker_handle_.reset();
  }

  blink::mojom::ServiceWorkerContainerInfoForClientPtr container_info;
  blink::mojom::ControllerServiceWorkerInfoPtr controller;
  if (service_worker_handle_ &&
      service_worker_handle_->service_worker_client()) {
    mojo::PendingRemote<network::mojom::CrossOriginEmbedderPolicyReporter>
        coep_reporter;
    if (coep_reporter_) {
      coep_reporter_->Clone(coep_reporter.InitWithNewPipeAndPassReceiver());
    }
    mojo::PendingRemote<network::mojom::DocumentIsolationPolicyReporter>
        dip_reporter;
    if (dip_reporter_) {
      dip_reporter_->Clone(dip_reporter.InitWithNewPipeAndPassReceiver());
    }
    std::tie(container_info, controller) =
        service_worker_handle_->scoped_service_worker_client()
            ->CommitResponseAndRelease(
                /*rfh_id=*/std::nullopt, policy_container_host->policies(),
                std::move(coep_reporter), std::move(dip_reporter),
                ukm_source_id());
  }

  mojo::PendingReceiver<blink::mojom::ReportingObserver>
      coep_reporting_observer;
  if (coep_reporter_) {
    mojo::PendingRemote<blink::mojom::ReportingObserver> coep_reporting_remote;
    coep_reporting_observer =
        coep_reporting_remote.InitWithNewPipeAndPassReceiver();
    coep_reporter_->BindObserver(std::move(coep_reporting_remote));
  }

  mojo::PendingReceiver<blink::mojom::ReportingObserver> dip_reporting_observer;
  if (dip_reporter_) {
    mojo::PendingRemote<blink::mojom::ReportingObserver> dip_reporting_remote;
    dip_reporting_observer =
        dip_reporting_remote.InitWithNewPipeAndPassReceiver();
    dip_reporter_->BindObserver(std::move(dip_reporting_remote));
  }

  // Check whether the shared worker has access to cross-origin isolated APIs.
  bool cross_origin_isolated = GetProcessHost()
                                   ->GetProcessLock()
                                   .agent_cluster_key()
                                   .IsCrossOriginIsolated() ||
                               GetProcessHost()
                                   ->GetProcessLock()
                                   .GetWebExposedIsolationInfo()
                                   .is_isolated();

  const blink::StorageKey& worker_storage_key = GetWorkerStorageKey();
  const blink::StorageKey& constructor_key_for_renderer =
      restrict_creator_origin ? worker_storage_key
                              : instance_.creator_storage_key();
  const url::Origin& worker_origin_for_renderer = worker_storage_key.origin();

  // Send the CreateSharedWorker message.
  factory_.Bind(std::move(factory));
  factory_->CreateSharedWorker(
      std::move(info), token_, constructor_key_for_renderer,
      worker_origin_for_renderer,
      creator_policy_container_host_->policies().is_web_secure_context,
      GetContentClient()->browser()->GetUserAgent(),
      GetContentClient()->browser()->GetUserAgentMetadata(),
      devtools_handle_->pause_on_start(),
      blink::DevToolsWorkerToken(devtools_handle_->dev_tools_token()),
      std::move(renderer_preferences), std::move(preference_watcher_receiver),
      std::move(content_settings), std::move(container_info),
      std::move(result.main_script_load_params),
      std::move(result.subresource_loader_factories), std::move(controller),
      policy_container_host->CreatePolicyContainerForBlink(),
      receiver_.BindNewPipeAndPassRemote(), std::move(worker_receiver_),
      std::move(browser_interface_broker), ukm_source_id_,
      RequiresCrossSiteRequestForCookies(), storage_access_api_status_,
      std::move(coep_reporting_observer), std::move(dip_reporting_observer),
      cross_origin_isolated);
  if (service_worker_handle_ &&
      service_worker_handle_->service_worker_client()) {
    service_worker_handle_->service_worker_client()->SetContainerReady();
  }

  // Monitor the lifetime of the worker.
  worker_.set_disconnect_handler(base::BindOnce(
      &SharedWorkerHost::OnWorkerConnectionLost, weak_factory_.GetWeakPtr()));
}

//  This is similar to
//  RenderFrameHostImpl::CreateNetworkServiceDefaultFactoryAndObserve, but this
//  host doesn't observe network service crashes. Instead, the renderer detects
//  the connection error and terminates the worker.
mojo::PendingRemote<network::mojom::URLLoaderFactory>
SharedWorkerHost::CreateNetworkFactoryForSubresources(
    bool* bypass_redirect_checks) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(bypass_redirect_checks, base::NotFatalUntil::M160);

  network::mojom::URLLoaderFactoryParamsPtr factory_params =
      CreateNetworkFactoryParamsForSubresources();
  net::IsolationInfo isolation_info = factory_params->isolation_info;
  url::Origin origin = base::FeatureList::IsEnabled(
                           blink::features::kCSPSandboxedWorkerOpaqueOrigin)
                           ? GetWorkerStorageKey().origin()
                           : url::Origin::Create(instance_.url());

  return url_loader_factory::CreatePendingRemote(
      ContentBrowserClient::URLLoaderFactoryType::kWorkerSubResource,
      url_loader_factory::TerminalParams::ForNetworkContext(
          GetProcessHost()->GetStoragePartition()->GetNetworkContext(),
          std::move(factory_params),
          url_loader_factory::HeaderClientOption::kAllow,
          url_loader_factory::FactoryOverrideOption::kAllow),
      url_loader_factory::ContentClientParams(
          GetProcessHost()->GetBrowserContext(),
          /*frame=*/nullptr, GetProcessHost()->GetDeprecatedID(), origin,
          std::move(isolation_info),
          ukm::SourceIdObj::FromInt64(ukm_source_id_), bypass_redirect_checks),
      devtools_instrumentation::WillCreateURLLoaderFactoryParams::
          ForSharedWorker(this));
}

network::mojom::URLLoaderFactoryParamsPtr
SharedWorkerHost::CreateNetworkFactoryParamsForSubresources() {
  // Use the creator's origin as the lock to permit outside settings fetches
  // (e.g., static imports in module workers) that use the creator's origin as
  // the initiator, provided the worker's process is permitted to host that
  // origin.
  const url::Origin origin_lock = GetEffectiveOriginLockForSubresources();
  const bool require_cross_site_request_for_cookies =
      RequiresCrossSiteRequestForCookies();
  mojo::PendingRemote<network::mojom::CrossOriginEmbedderPolicyReporter>
      coep_reporter;
  if (coep_reporter_) {
    coep_reporter_->Clone(coep_reporter.InitWithNewPipeAndPassReceiver());
  }
  mojo::PendingRemote<network::mojom::DocumentIsolationPolicyReporter>
      dip_reporter;
  if (dip_reporter_) {
    dip_reporter_->Clone(dip_reporter.InitWithNewPipeAndPassReceiver());
  }

  const url::Origin worker_origin =
      base::FeatureList::IsEnabled(
          blink::features::kCSPSandboxedWorkerOpaqueOrigin)
          ? GetWorkerRendererOrigin()
          : origin_lock;
  network::mojom::URLLoaderFactoryParamsPtr factory_params =
      URLLoaderFactoryParamsHelper::CreateForWorker(
          GetProcessHost(), origin_lock,
          ComputeIsolationInfoForNetworkRequest(/*is_websocket_request=*/false),
          std::move(coep_reporter), std::move(dip_reporter),
          GetStoragePartitionImpl()
              ->CreateURLLoaderNetworkObserverForServiceOrSharedWorker(
                  ToOriginatingProcessId(GetProcessHost()->GetID()),
                  worker_origin, GetWorkerStorageKey()),
          /*devtools_observer=*/mojo::NullRemote(),
          mojo::Clone(worker_client_security_state_), network_restrictions_id_,
          /*debug_tag=*/
          "SharedWorkerHost::CreateNetworkFactoryForSubresource",
          require_cross_site_request_for_cookies,
          /*is_for_service_worker=*/false);
  return factory_params;
}

blink::StorageKey SharedWorkerHost::GetBucketStorageKey() {
  return GetWorkerStorageKey();
}

blink::mojom::PermissionStatus SharedWorkerHost::GetPermissionStatus(
    blink::PermissionType permission_type) {
  return GetProcessHost()
      ->GetBrowserContext()
      ->GetPermissionController()
      ->GetPermissionStatusForWorker(
          content::PermissionDescriptorUtil::
              CreatePermissionDescriptorForPermissionType(permission_type),
          GetProcessHost(), GetWorkerStorageKey().origin());
}

void SharedWorkerHost::BindCacheStorageForBucket(
    const storage::BucketInfo& bucket,
    mojo::PendingReceiver<blink::mojom::CacheStorage> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  BindCacheStorageInternal(std::move(receiver), bucket.ToBucketLocator());
}

void SharedWorkerHost::BindCacheStorageInternal(
    mojo::PendingReceiver<blink::mojom::CacheStorage> receiver,
    const storage::BucketLocator& bucket_locator) {
  mojo::PendingRemote<network::mojom::CrossOriginEmbedderPolicyReporter>
      coep_reporter;
  if (coep_reporter_) {
    coep_reporter_->Clone(coep_reporter.InitWithNewPipeAndPassReceiver());
  }

  mojo::PendingRemote<network::mojom::DocumentIsolationPolicyReporter>
      dip_reporter;
  if (dip_reporter_) {
    dip_reporter_->Clone(dip_reporter.InitWithNewPipeAndPassReceiver());
  }

  GetProcessHost()->BindCacheStorage(
      cross_origin_embedder_policy(), std::move(coep_reporter),
      worker_client_security_state_->document_isolation_policy,
      std::move(dip_reporter), bucket_locator, std::move(receiver));
}

void SharedWorkerHost::CreateLockManager(
    mojo::PendingReceiver<blink::mojom::LockManager> receiver) {
  GetStoragePartitionImpl()->BindLockManager(
      GetWorkerStorageKey(), token().value(), std::move(receiver));
  GetStoragePartitionImpl()->GetLockManager()->AddLockObserver(token().value(),
                                                               this);
}

bool SharedWorkerHost::OnLockContention() {
  std::vector<RenderFrameHostImpl*> bf_cached_clients;

  for (const ClientInfo& info : clients_) {
    auto* const rfh = RenderFrameHostImpl::FromID(info.render_frame_host_id);
    if (!rfh) {
      continue;
    }
    if (rfh->IsActive()) {
      return false;
    }
    if (rfh->IsInBackForwardCache()) {
      bf_cached_clients.push_back(rfh);
    }
  }

  // If we reach here, all the clients are in the back-forward cache. Evict
  // them to avoid deadlock.
  bool evicted = !bf_cached_clients.empty();
  for (RenderFrameHostImpl* rfh_to_evict : bf_cached_clients) {
    rfh_to_evict->EvictFromBackForwardCacheWithReason(
        BackForwardCacheMetrics::NotRestoredReason::kWebLocksContention);
  }
  return evicted;
}

void SharedWorkerHost::GetSandboxedFileSystemForBucket(
    const storage::BucketInfo& bucket,
    const std::vector<std::string>& directory_path_components,
    blink::mojom::BucketHost::GetDirectoryCallback callback) {
  GetProcessHost()->GetSandboxedFileSystemForBucket(
      bucket.ToBucketLocator(), directory_path_components, std::move(callback));
}

storage::BucketClientInfo SharedWorkerHost::GetBucketClientInfo() const {
  return storage::BucketClientInfo{GetProcessHost()->GetDeprecatedID(),
                                   token()};
}

void SharedWorkerHost::AllowFileSystem(
    const GURL& url,
    base::OnceCallback<void(bool)> callback) {
  GetContentClient()->browser()->AllowWorkerFileSystem(
      url, GetProcessHost()->GetBrowserContext(), GetRenderFrameIDsForWorker(),
      GetWorkerStorageKey(), std::move(callback));
}

void SharedWorkerHost::AllowIndexedDB(const GURL& url,
                                      base::OnceCallback<void(bool)> callback) {
  std::move(callback).Run(GetContentClient()->browser()->AllowWorkerIndexedDB(
      url, GetProcessHost()->GetBrowserContext(), GetRenderFrameIDsForWorker(),
      GetWorkerStorageKey()));
}

void SharedWorkerHost::AllowCacheStorage(
    const GURL& url,
    base::OnceCallback<void(bool)> callback) {
  std::move(callback).Run(
      GetContentClient()->browser()->AllowWorkerCacheStorage(
          url, GetProcessHost()->GetBrowserContext(),
          GetRenderFrameIDsForWorker(), GetWorkerStorageKey()));
}

void SharedWorkerHost::AllowWebLocks(const GURL& url,
                                     base::OnceCallback<void(bool)> callback) {
  std::move(callback).Run(GetContentClient()->browser()->AllowWorkerWebLocks(
      url, GetProcessHost()->GetBrowserContext(), GetRenderFrameIDsForWorker(),
      GetWorkerStorageKey()));
}

void SharedWorkerHost::CreateWebTransportConnector(
    mojo::PendingReceiver<blink::mojom::WebTransportConnector> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  const url::Origin origin = GetWorkerStorageKey().origin();
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<WebTransportConnectorImpl>(
          GetProcessHost()->GetDeprecatedID(), /*frame=*/nullptr,
          WeakDocumentPtr(), origin, GetNetworkAnonymizationKey(),
          worker_client_security_state_->Clone(), network_restrictions_id_,
          GetDevToolsToken()),
      std::move(receiver));
}

void SharedWorkerHost::CreateWebSocketConnector(
    mojo::PendingReceiver<blink::mojom::WebSocketConnector> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  const blink::StorageKey& storage_key = GetWorkerStorageKey();

  mojo::MakeSelfOwnedReceiver(
      std::make_unique<WebSocketConnectorImpl>(
          GlobalRenderFrameHostId(GetProcessHost()->GetID(),
                                  IPC::mojom::kRoutingIdNone),
          WeakDocumentPtr(), storage_key.origin(),
          ComputeIsolationInfoForNetworkRequest(/*is_websocket_request=*/true),
          worker_client_security_state_->Clone(),
          net::StorageAccessApiStatus::kNone, network_restrictions_id_,
          GetDevToolsToken()),
      std::move(receiver));
}

net::IsolationInfo SharedWorkerHost::ComputeIsolationInfoForNetworkRequest(
    bool is_websocket_request) const {
  const blink::StorageKey& storage_key = GetWorkerStorageKey();
  net::IsolationInfo isolation_info = storage_key.ToPartialNetIsolationInfo();
  const bool require_cross_site_request_for_cookies =
      RequiresCrossSiteRequestForCookies();

  if (is_websocket_request) {
    base::UmaHistogramBoolean(
        "Content.SharedWorker.WebSocket.DoesRequireCrossSiteRequestForCookies",
        require_cross_site_request_for_cookies);
  }

  if (require_cross_site_request_for_cookies) {
    // If the worker requires cross-site cookie semantics (e.g. a worker in a
    // third-party context, one created via the Storage Access API, or one
    // running in a process not permitted to host the creator's origin), we must
    // ensure that the SiteForCookies is null. This prevents the network service
    // from incorrectly attaching SameSite=Strict/Lax or first-party CHIPS
    // cookies to the request.
    CHECK(!isolation_info.IsEmpty());
    isolation_info = net::IsolationInfo::Create(
        isolation_info.request_type(), *isolation_info.top_frame_origin(),
        *isolation_info.frame_origin(), net::SiteForCookies(),
        isolation_info.nonce(), GetNetworkIsolationPartition());
  }
  return isolation_info;
}

bool SharedWorkerHost::ShouldRestrictCreatorOriginForProcess() const {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  return restrict_creator_origin_for_process_;
}

const url::Origin& SharedWorkerHost::GetEffectiveOriginLockForSubresources()
    const {
  return ShouldRestrictCreatorOriginForProcess()
             ? GetWorkerStorageKey().origin()
             : instance_.creator_storage_key().origin();
}

const url::Origin& SharedWorkerHost::GetWorkerRendererOrigin() const {
  return renderer_origin_;
}

bool SharedWorkerHost::RequiresCrossSiteRequestForCookies() const {
  return instance_.DoesRequireCrossSiteRequestForCookies() ||
         ShouldRestrictCreatorOriginForProcess() ||
         is_csp_sandboxed_to_opaque_origin_;
}

void SharedWorkerHost::BindCacheStorage(
    mojo::PendingReceiver<blink::mojom::CacheStorage> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  BindCacheStorageInternal(
      std::move(receiver),
      storage::BucketLocator::ForDefaultBucket(GetWorkerStorageKey()));
}

void SharedWorkerHost::CreateBroadcastChannelProvider(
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

void SharedWorkerHost::CreateBlobUrlStoreProvider(
    mojo::PendingReceiver<blink::mojom::BlobURLStore> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

  auto* storage_partition_impl = GetStoragePartitionImpl();
  const blink::StorageKey& worker_storage_key = GetWorkerStorageKey();
  const url::Origin& renderer_origin = GetWorkerRendererOrigin();

  // Pass `GetWorkerRendererOrigin()` rather than `worker_storage_key.origin()`
  // because when `kDataUrlWorkerOpaqueOrigin` is disabled on a permitted
  // process, a data: URL shared worker's `worker_storage_key.origin()` remains
  // non-opaque while its renderer-side origin is opaque. We must use the origin
  // actually used by the renderer.
  storage_partition_impl->GetBlobUrlRegistry()->AddReceiver(
      worker_storage_key, renderer_origin, GetProcessHost()->GetDeprecatedID(),
      std::move(receiver),
      /*context_type_for_debugging=*/"Shared Worker",
      base::BindRepeating(
          [](base::WeakPtr<SharedWorkerHost> host) -> std::string {
            if (!host) {
              return "destroyed SharedWorkerHost";
            }
            return host->GetWorkerStorageKey().GetDebugString();
          },
          weak_factory_.GetWeakPtr()),
      // Storage access can only be granted to dedicated workers.
      base::BindRepeating([]() -> bool { return false; }),
      !(GetContentClient()->browser()->IsBlobUrlPartitioningEnabled(
          GetProcessHost()->GetBrowserContext())),
      (renderer_origin.opaque() && !worker_storage_key.origin().opaque())
          ? storage::BlobURLValidityCheckBehavior::
                ALLOW_OPAQUE_ORIGIN_STORAGE_KEY_MISMATCH
          : storage::BlobURLValidityCheckBehavior::DEFAULT);
}

void SharedWorkerHost::CreateBucketManagerHost(
    mojo::PendingReceiver<blink::mojom::BucketManagerHost> receiver) {
  GetProcessHost()->BindBucketManagerHost(AsWeakPtr(), std::move(receiver));
}

void SharedWorkerHost::CreateFileSystemAccessManager(
    mojo::PendingReceiver<blink::mojom::FileSystemAccessManager> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  GetStoragePartitionImpl()->GetFileSystemAccessManager()->BindReceiver(
      FileSystemAccessManagerImpl::BindingContext(
          GetWorkerStorageKey(),
          // TODO(crbug.com/41473757): Obtain and use a better URL for workers
          // instead of the origin as source url. This URL will be used for
          // SafeBrowsing checks and for the Quarantine Service.
          GetWorkerStorageKey().origin().GetURL(),
          GetProcessHost()->GetDeprecatedID(),
          // SharedWorkers created via StorageAccessHandle.SharedWorker(),
          // with `sameSiteCookies: 'none'` (which cross-site SAA iframes can
          // attach to), or running in a process not permitted to host the
          // creator's origin are not fully first-party contexts.
          RequiresCrossSiteRequestForCookies()),
      std::move(receiver));
}

#if BUILDFLAG(ENABLE_COMPUTE_PRESSURE)
void SharedWorkerHost::BindPressureService(
    mojo::PendingReceiver<blink::mojom::WebPressureManager> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

  if (!network::IsOriginPotentiallyTrustworthy(
          GetWorkerStorageKey().origin())) {
    return;
  }

  // https://www.w3.org/TR/compute-pressure/#policy-control
  if (std::ranges::any_of(GetRenderFrameIDsForWorker(), [](const auto& id) {
        auto* render_frame_host = RenderFrameHostImpl::FromID(id);
        return render_frame_host &&
               !render_frame_host->IsFeatureEnabled(
                   network::mojom::PermissionsPolicyFeature::kComputePressure);
      })) {
    for (const auto& id : GetRenderFrameIDsForWorker()) {
      auto* rfh = RenderFrameHostImpl::FromID(id);
      if (!rfh) {
        continue;
      }

      if (rfh->IsFeatureEnabled(
              network::mojom::PermissionsPolicyFeature::kComputePressure)) {
        rfh->AddMessageToConsole(
            blink::mojom::ConsoleMessageLevel::kWarning,
            "This frame is connected to a Shared Worker that has requested "
            "access to the Compute Pressure API. This worker can't access the "
            "API because another frame connected that is not allowed to access "
            "this feature due to Permissions Policy.");
      } else {
        rfh->AddMessageToConsole(
            blink::mojom::ConsoleMessageLevel::kWarning,
            "This frame is connected to a Shared Worker that has requested "
            "access to the Compute Pressure API. This worker can't access the "
            "API because this frame is not allowed to access this feature due "
            "to Permissions Policy.");
      }
    }

    return;
  }

  if (!pressure_service_) {
    pressure_service_ = std::make_unique<PressureServiceForSharedWorker>(this);
  }

  pressure_service_->BindReceiver(std::move(receiver));
}
#endif  // BUILDFLAG(ENABLE_COMPUTE_PRESSURE)

void SharedWorkerHost::CreateCodeCacheHost(
    mojo::PendingReceiver<blink::mojom::CodeCacheHost> receiver) {
  // Create a new CodeCacheHostImpl and bind it to the given receiver.
  code_cache_host_receivers_.Add(GetProcessHost()->GetID(),
                                 GetNetworkIsolationKey(),
                                 GetWorkerStorageKey(), std::move(receiver));
}

void SharedWorkerHost::Destruct() {
  // Ask the service to destroy |this| which will terminate the worker.
  service_->DestroyHost(this);
}

SharedWorkerHost::ClientInfo::ClientInfo(
    mojo::Remote<blink::mojom::SharedWorkerClient> client,
    int connection_request_id,
    GlobalRenderFrameHostId render_frame_host_id)
    : client(std::move(client)),
      connection_request_id(connection_request_id),
      render_frame_host_id(render_frame_host_id) {}

SharedWorkerHost::ClientInfo::~ClientInfo() {}

void SharedWorkerHost::OnConnected(int connection_request_id) {
#if BUILDFLAG(IS_CHROMEOS)
  startup_watchdog_timer_.Stop();
#endif  // BUILDFLAG(IS_CHROMEOS)
  for (const ClientInfo& info : clients_) {
    if (info.connection_request_id != connection_request_id) {
      continue;
    }
    info.client->OnConnected(std::vector<blink::mojom::WebFeature>(
        used_features_.begin(), used_features_.end()));
    return;
  }
}

void SharedWorkerHost::OnContextClosed() {
  // Not possible: there is no Mojo connection on which OnContextClosed can
  // be called.
  CHECK(started_, base::NotFatalUntil::M160);

  RecordDestructionSource(SharedWorkerHostDestructionSource::kOnContextClosed);
  Destruct();
}

void SharedWorkerHost::OnReadyForInspection(
    mojo::PendingRemote<blink::mojom::DevToolsAgent> agent_remote,
    mojo::PendingReceiver<blink::mojom::DevToolsAgentHost>
        agent_host_receiver) {
#if BUILDFLAG(IS_CHROMEOS)
  ready_for_inspection_ = true;
#endif  // BUILDFLAG(IS_CHROMEOS)
  devtools_handle_->WorkerReadyForInspection(std::move(agent_remote),
                                             std::move(agent_host_receiver));
}

void SharedWorkerHost::OnScriptLoadFailed(const std::string& error_message) {
#if BUILDFLAG(IS_CHROMEOS)
  startup_watchdog_timer_.Stop();
#endif  // BUILDFLAG(IS_CHROMEOS)
  for (const ClientInfo& info : clients_) {
    info.client->OnScriptLoadFailed(error_message);
  }
}

void SharedWorkerHost::OnReportException(
    blink::mojom::SharedWorkerExceptionDetailsPtr details) {
  for (const ClientInfo& info : clients_) {
    info.client->OnReportException(details.Clone());
  }
}

// [spec]:
// https://html.spec.whatwg.org/C/#check-a-global-object's-embedder-policy
bool SharedWorkerHost::CheckCrossOriginEmbedderPolicy(
    network::CrossOriginEmbedderPolicy creator_cross_origin_embedder_policy,
    network::CrossOriginEmbedderPolicy worker_cross_origin_embedder_policy) {
  // [spec]: 4. If ownerPolicy's report-only value is "require-corp" or
  // "credentialless" and policy's value is "unsafe-none", then queue a
  // cross-origin embedder policy inheritance violation with response, "worker
  // initialization", owner's policy's report only reporting endpoint,
  // "reporting", and owner.
  // TODO(crbug.com/40122193): Add reporters.

  // [spec]: 5. If ownerPolicy's value is "unsafe-none" or policy's value is
  // "require-corp" or "credentialless", then return true.
  if (!network::CompatibleWithCrossOriginIsolated(
          creator_cross_origin_embedder_policy) ||
      network::CompatibleWithCrossOriginIsolated(
          worker_cross_origin_embedder_policy)) {
    return true;
  }

  // [spec]: 7. Return false.
  return false;
}

void SharedWorkerHost::OnFeatureUsed(blink::mojom::WebFeature feature) {
  // Avoid reporting a feature more than once, and enable any new clients to
  // observe features that were historically used.
  if (!used_features_.insert(feature).second) {
    return;
  }
  for (const ClientInfo& info : clients_) {
    info.client->OnFeatureUsed(feature);
  }
}

void SharedWorkerHost::SetPermissionsPolicyHeader(
    const network::ParsedPermissionsPolicy& permissions_policy_header) {
  if (!base::FeatureList::IsEnabled(
          blink::features::kPermissionsPolicyForSharedWorkers)) {
    mojo::ReportBadMessage("SWH_PERMISSIONS_POLICY_DISABLED");
    return;
  }
  if (permissions_policy_) {
    mojo::ReportBadMessage("SWH_PERMISSIONS_POLICY_HEADER_ALREADY_SET");
    return;
  }
  permissions_policy_ = network::PermissionsPolicy::CreateFromInheritedPolicy(
      instance_.allow_parameter(), permissions_policy_header,
      GetWorkerRendererOrigin());
  CHECK(pending_broker_receiver_.is_valid());
  broker_receiver_.Bind(std::move(pending_broker_receiver_));
}

void SharedWorkerHost::RenderProcessHostDestroyed(RenderProcessHost* host) {
  // Remove `this` as a RenderProcessHost observer. The destructor for `this`
  // also calls RemoveObserver, but the process may be cleared by the time that
  // call is reached, so call it here first.
  host->RemoveObserver(this);
  RecordDestructionSource(
      SharedWorkerHostDestructionSource::kRenderProcessHostDestroyed);
  Destruct();
}

StoragePartitionImpl* SharedWorkerHost::GetStoragePartitionImpl() {
  return service_->storage_partition();
}

#if BUILDFLAG(IS_CHROMEOS)
void SharedWorkerHost::OnStartupWatchdogExpired() {
  RenderProcessHost* rph =
      site_instance_->HasProcess() ? site_instance_->GetProcess() : nullptr;
  const bool is_otr = site_instance_->GetBrowserContext() &&
                      site_instance_->GetBrowserContext()->IsOffTheRecord();
  const std::string origin_for_log =
      is_otr ? "<redacted>"
             : instance_.worker_storage_key().origin().Serialize();
  LOG(WARNING)
      << "SharedWorkerHost startup stalled for "
      << kStartupWatchdogTimeout.InSeconds() << "s: origin=" << origin_for_log
      << " scheme=" << instance_.url().scheme() << " otr=" << is_otr
      << " started=" << started_
      << " ready_for_inspection=" << ready_for_inspection_
      << " pause_on_start=" << devtools_handle_->pause_on_start()
      << " frozen=" << is_frozen_ << " clients=" << clients_.size()
      << " process_assignment="
      << static_cast<int>(site_instance_->GetLastProcessAssignmentOutcome())
      << " rph_id=" << (rph ? rph->GetID() : ChildProcessId()) << " rph_pid="
      << (rph && rph->GetProcess().IsValid() ? rph->GetProcess().Pid()
                                             : base::kNullProcessId)
      << " rph_alive=" << (rph && rph->IsInitializedAndNotDead())
      << " rph_ready_ctor=" << rph_ready_at_ctor_
      << " rph_ready_start=" << rph_ready_at_start_
      << " rph_ready_now=" << (rph && rph->IsReady())
      << " factory_bound=" << factory_.is_bound() << " factory_connected="
      << (factory_.is_bound() && factory_.is_connected())
      << " worker_bound=" << worker_.is_bound()
      << " worker_connected=" << (worker_.is_bound() && worker_.is_connected());
}
#endif  // BUILDFLAG(IS_CHROMEOS)

std::vector<GlobalRenderFrameHostId>
SharedWorkerHost::GetRenderFrameIDsForWorker() {
  std::vector<GlobalRenderFrameHostId> result;
  result.reserve(clients_.size());
  for (const ClientInfo& info : clients_) {
    result.push_back(info.render_frame_host_id);
  }
  return result;
}

base::WeakPtr<SharedWorkerHost> SharedWorkerHost::AsWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

net::NetworkIsolationPartition SharedWorkerHost::GetNetworkIsolationPartition()
    const {
  if (instance_.same_site_cookies() ==
          blink::mojom::SharedWorkerSameSiteCookies::kNone &&
      GetWorkerStorageKey().top_level_site().IsSameSiteWith(
          GetWorkerStorageKey().origin())) {
    return net::NetworkIsolationPartition::kSharedWorkerSameSiteCookiesNone;
  }
  return net::NetworkIsolationPartition::kGeneral;
}

net::NetworkIsolationKey SharedWorkerHost::GetNetworkIsolationKey() const {
  // Note: Since shared workers are partitioned by the storage key, we'll use
  // the storage key to create a NIK that matches the current partitioning
  // scheme. In other words, if storage partitioning is disabled, frames with
  // different top-level sites will be able to share the same shared worker, so
  // it doesn't make sense to incorporate the top-level site into the NIK in
  // that case either.
  return ComputeIsolationInfoForNetworkRequest(/*is_websocket_request=*/false)
      .network_isolation_key();
}

net::NetworkAnonymizationKey SharedWorkerHost::GetNetworkAnonymizationKey()
    const {
  return ComputeIsolationInfoForNetworkRequest(/*is_websocket_request=*/false)
      .network_anonymization_key();
}

const blink::StorageKey& SharedWorkerHost::GetWorkerStorageKey() const {
  return worker_storage_key_;
}

bool SharedWorkerHost::IsFeatureEnabled(
    network::mojom::PermissionsPolicyFeature feature) const {
  return permissions_policy_ && permissions_policy_->IsFeatureEnabled(feature);
}

void SharedWorkerHost::ReportNoBinderForInterface(const std::string& error) {
  broker_receiver_.ReportBadMessage(error + " for the shared worker scope");
}

void SharedWorkerHost::AddClient(
    mojo::PendingRemote<blink::mojom::SharedWorkerClient> client,
    GlobalRenderFrameHostId client_render_frame_host_id,
    const blink::MessagePortChannel& port) {
  mojo::Remote<blink::mojom::SharedWorkerClient> remote_client(
      std::move(client));

  // Pass the actual creation context type, so the client can understand if
  // there is a mismatch between security levels.
  remote_client->OnCreated(instance_.creation_context_type());

#if BUILDFLAG(ENABLE_COMPUTE_PRESSURE)
  // Stop delivering Compute Pressure data if the added client is not allowed
  // to use the policy-controlled feature.
  // see https://www.w3.org/TR/compute-pressure/#policy-control
  auto* render_frame_host =
      RenderFrameHostImpl::FromID(client_render_frame_host_id);
  if (pressure_service_ && render_frame_host &&
      !render_frame_host->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kComputePressure)) {
    render_frame_host->AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kWarning,
        "This frame is now connected to a Shared Worker using the Compute "
        "Pressure API. This worker will no longer receive Compute Pressure "
        "events because this frame is not allowed to access this feature due "
        "to Permissions Policy.");

    for (const auto& id : GetRenderFrameIDsForWorker()) {
      auto* rfh = RenderFrameHostImpl::FromID(id);
      if (!rfh) {
        continue;
      }

      rfh->AddMessageToConsole(
          blink::mojom::ConsoleMessageLevel::kWarning,
          "This frame is connected to a Shared Worker using the Compute "
          "Pressure API. This worker will no longer receive Compute Pressure "
          "events because another frame connected that is not allowed to "
          "access this feature due to Permissions Policy.");
    }

    pressure_service_.reset();
  }
#endif  // BUILDFLAG(ENABLE_COMPUTE_PRESSURE)

  clients_.emplace_back(std::move(remote_client), next_connection_request_id_++,
                        client_render_frame_host_id);
  ClientInfo& info = clients_.back();

  // Observe when the client goes away.
  info.client.set_disconnect_handler(base::BindOnce(
      &SharedWorkerHost::OnClientConnectionLost, weak_factory_.GetWeakPtr()));

  if (base::FeatureList::IsEnabled(blink::features::kFreezeSharedWorker)) {
    // Re-evaluate the worker status upon acquiring a new client.
    OnClientStateChanged();
  }
  worker_->Connect(info.connection_request_id, port.ReleaseHandle());

  // Notify that a new client was added now.
  service_->NotifyClientAdded(token_, client_render_frame_host_id);
}

void SharedWorkerHost::SetServiceWorkerHandle(
    std::unique_ptr<ServiceWorkerMainResourceHandle> service_worker_handle) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  service_worker_handle_ = std::move(service_worker_handle);
}

void SharedWorkerHost::PruneNonExistentClients() {
  CHECK(!started_, base::NotFatalUntil::M160);

  auto it = clients_.begin();
  auto end = clients_.end();
  while (it != end) {
    if (!RenderFrameHostImpl::FromID(it->render_frame_host_id)) {
      service_->NotifyClientRemoved(token_, it->render_frame_host_id);
      it = clients_.erase(it);
    } else {
      ++it;
    }
  }
  // The worker will be destroyed if there are no clients left.
  if (!clients_.empty() &&
      base::FeatureList::IsEnabled(blink::features::kFreezeSharedWorker)) {
    // Freeze the worker if we pruned the last active client, leaving only
    // BFCached clients.
    OnClientStateChanged();
  }
}

bool SharedWorkerHost::HasClients() const {
  return !clients_.empty();
}

bool SharedWorkerHost::ContainsClient(
    const RenderFrameHostImpl* render_frame_host) const {
  const GlobalRenderFrameHostId& client_render_frame_host_id =
      render_frame_host->GetGlobalId();
  return std::any_of(
      clients_.begin(), clients_.end(), [&](const ClientInfo& info) {
        return info.render_frame_host_id == client_render_frame_host_id;
      });
}

bool SharedWorkerHost::HasActiveClients() const {
  return std::ranges::any_of(clients_, [](const auto& client_info) {
    RenderFrameHostImpl* rfh =
        RenderFrameHostImpl::FromID(client_info.render_frame_host_id);
    return rfh && rfh->IsActive();
  });
}

bool SharedWorkerHost::EvictBFCachedClientsIfLastActive(
    RenderFrameHostImpl* render_frame_host) {
  std::vector<RenderFrameHostImpl*> bf_cached_clients;

  for (const ClientInfo& info : clients_) {
    RenderFrameHostImpl* const other_rfh =
        RenderFrameHostImpl::FromID(info.render_frame_host_id);
    if (!other_rfh || other_rfh->GetOutermostMainFrame() == render_frame_host) {
      // Skip frames on the same page (e.g., self, iframes) and destroyed ones,
      continue;
    }
    if (other_rfh->IsActive()) {
      // If any other client is still active, then this is not the last active
      // client.
      return false;
    }
    if (other_rfh->IsInBackForwardCache()) {
      bf_cached_clients.push_back(other_rfh);
    }
  }
  for (RenderFrameHostImpl* rfh_to_evict : bf_cached_clients) {
    rfh_to_evict->EvictFromBackForwardCacheWithReason(
        BackForwardCacheMetrics::NotRestoredReason::
            kSharedWorkerWithNoActiveClient);
  }
  return true;
}

void SharedWorkerHost::OnClientStateChanged() {
  bool has_active_client = HasActiveClients();

  // Resume if there is an active client, or freeze if there are none.
  if (is_frozen_ && has_active_client) {
    worker_->Resume();
    is_frozen_ = false;
  } else if (!is_frozen_ && !has_active_client) {
    if (instance_.extended_lifetime()) {
      // If the worker has extended lifetime, it will be frozen after a delay
      // if there are no active clients.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(&SharedWorkerHost::FreezeIfNoActiveClient,
                         weak_factory_.GetWeakPtr()),
          kSharedWorkerDestructionDelay);
      return;
    }
    worker_->Freeze();
    is_frozen_ = true;
  }
}

void SharedWorkerHost::FreezeIfNoActiveClient() {
  if (clients_.empty()) {
    RecordDestructionSource(SharedWorkerHostDestructionSource::kNoClients);
    Destruct();
    return;
  }
  if (HasActiveClients()) {
    // Cancel the freeze if a client became active during the delay.
    return;
  }
  if (!is_frozen_) {
    worker_->Freeze();
    is_frozen_ = true;
  }
}

const base::UnguessableToken& SharedWorkerHost::GetDevToolsToken() const {
  return devtools_handle_->dev_tools_token();
}

mojo::Remote<blink::mojom::SharedWorker>
SharedWorkerHost::TerminateRemoteWorkerForTesting() {
  mojo::Remote<blink::mojom::SharedWorker> worker = std::move(worker_);

  // Tell the remote worker to terminate.
  if (worker && worker.is_connected()) {
    worker.reset_on_disconnect();
    worker->Terminate();
  }

  return worker;
}

void SharedWorkerHost::OnClientConnectionLost() {
  // We'll get a notification for each dropped connection.
  for (auto it = clients_.begin(); it != clients_.end(); ++it) {
    if (!it->client.is_connected()) {
      // Notify the service that the client is gone.
      service_->NotifyClientRemoved(token_, it->render_frame_host_id);
      clients_.erase(it);
      break;
    }
  }
  if (!clients_.empty() &&
      base::FeatureList::IsEnabled(blink::features::kFreezeSharedWorker)) {
    // The disconnected client might have been the last active one. Re-evaluate
    // the freeze state to freeze the worker if no active clients remain.
    OnClientStateChanged();
  }
  if (instance_.extended_lifetime()) {
    if (!clients_.empty()) {  // Early return.
      return;
    }
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&SharedWorkerHost::DestructIfNoClients,
                       weak_factory_.GetWeakPtr()),
        kSharedWorkerDestructionDelay);
    return;
  }
  DestructIfNoClients();
}

void SharedWorkerHost::DestructIfNoClients() {
  // If there are no clients left, then it's cleanup time.
  if (clients_.empty()) {
    RecordDestructionSource(SharedWorkerHostDestructionSource::kNoClients);
    Destruct();
  }
}

void SharedWorkerHost::OnWorkerConnectionLost() {
  // This will destroy |this| resulting in client's observing their mojo
  // connection being dropped.
  RecordDestructionSource(
      SharedWorkerHostDestructionSource::kWorkerConnectionLost);
  Destruct();
}

}  // namespace content
