// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/worker_host/shared_worker_service_impl.h"

#include <stddef.h>

#include <algorithm>
#include <iterator>
#include <optional>
#include <string>

#include "base/check_op.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/observer_list.h"
#include "base/timer/elapsed_timer.h"
#include "content/browser/agent_cluster_key.h"
#include "content/browser/cross_origin_storage/cross_origin_storage_types.h"
#include "content/browser/isolated_origin_util.h"
#include "content/browser/isolation_context.h"
#include "content/browser/loader/file_url_loader_factory.h"
#include "content/browser/origin_agent_cluster_isolation_state.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/browser/service_worker/service_worker_client.h"
#include "content/browser/service_worker/service_worker_main_resource_handle.h"
#include "content/browser/service_worker/service_worker_security_utils.h"
#include "content/browser/site_info.h"
#include "content/browser/site_instance_impl.h"
#include "content/browser/storage_partition_impl.h"
#include "content/browser/url_info.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/browser/web_exposed_isolation_info.h"
#include "content/browser/worker_host/shared_worker_host.h"
#include "content/browser/worker_host/worker_script_fetcher.h"
#include "content/browser/worker_host/worker_util.h"
#include "content/common/content_constants_internal.h"
#include "content/common/features.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/shared_worker_instance.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/isolation_info.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_response_headers.h"
#include "net/storage_access_api/status.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_features_bitset.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/messaging/message_port_channel.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/blink/public/mojom/loader/fetch_client_settings_object.mojom.h"
#include "third_party/blink/public/mojom/script/script_type.mojom.h"
#include "third_party/blink/public/mojom/worker/shared_worker_client.mojom.h"
#include "third_party/blink/public/mojom/worker/shared_worker_info.mojom.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace content {

namespace {

bool IsCreatorCrossOriginIsolatedThroughDip(const SiteInfo& creator_site_info) {
  return creator_site_info.agent_cluster_key().IsCrossOriginIsolated() &&
         creator_site_info.agent_cluster_key()
             .GetCrossOriginIsolationKey()
             ->cross_origin_isolated_through_dip &&
         SiteIsolationPolicy::IsPartialSiteIsolationEnabledGlobally();
}

// Returns an OriginAgentClusterIsolationState request if `target_origin` had
// origin-keyed process isolation in `creator_isolation_context` (via DIP, an
// OAC header, or BrowsingInstance-scoped default OAC) that would otherwise be
// lost in a new non-COI BrowsingInstance.
std::optional<OriginAgentClusterIsolationState> ComputeInheritedOacRequest(
    BrowserContext* browser_context,
    const SiteInfo& creator_site_info,
    const IsolationContext& creator_isolation_context,
    const url::Origin& target_origin,
    bool creator_dip_isolated) {
  if (target_origin.opaque() ||
      !SiteIsolationPolicy::IsProcessIsolationForOriginAgentClusterEnabled() ||
      !IsolatedOriginUtil::IsValidOriginForOriginAgentClusterOptIn(
          target_origin)) {
    return std::nullopt;
  }

  auto* policy = ChildProcessSecurityPolicyImpl::GetInstance();
  const bool creator_origin_keyed_by_header =
      creator_site_info.oac_status() ==
          AgentClusterKey::OACStatus::kOriginKeyedByHeader &&
      creator_site_info.agent_cluster_key().IsOriginKeyed() &&
      target_origin == creator_site_info.agent_cluster_key().GetOrigin();
  const bool browsing_instance_opted_in_oac =
      policy
          ->DetermineOriginAgentClusterIsolation(
              creator_isolation_context, target_origin,
              OriginAgentClusterIsolationState::CreateNonIsolatedByDefault())
          .process_isolation_oac_status() ==
      AgentClusterKey::OACStatus::kOriginKeyedByHeader;
  const bool browsing_instance_default_oac =
      creator_isolation_context.default_isolation_state()
          .requires_origin_keyed_process() &&
      !OriginAgentClusterIsolationState::CreateForDefaultIsolation(
           browser_context)
           .requires_origin_keyed_process() &&
      policy
          ->DetermineOriginAgentClusterIsolation(
              creator_isolation_context, target_origin,
              creator_isolation_context.default_isolation_state())
          .requires_origin_keyed_process();

  if (creator_dip_isolated || creator_origin_keyed_by_header ||
      browsing_instance_opted_in_oac || browsing_instance_default_oac) {
    return OriginAgentClusterIsolationState::CreateForOriginAgentCluster(
        /*had_oac_request=*/true,
        /*requires_origin_keyed_process=*/true);
  }
  return std::nullopt;
}

// Returns true if `target_origin`'s site had BrowsingInstance-scoped COOP
// site isolation (or DIP isolation without OAC) in `creator_isolation_context`
// that must be carried over into the worker's new BrowsingInstance.
bool ShouldPreserveCoopSiteIsolation(
    BrowserContext* browser_context,
    const SiteInfo& creator_site_info,
    const IsolationContext& creator_isolation_context,
    const std::optional<url::Origin>& effective_creator_origin,
    const url::Origin& target_origin,
    bool creator_dip_isolated_without_oac) {
  if (target_origin.opaque()) {
    return false;
  }
  const GURL site_url = SiteInfo::GetSiteForOrigin(target_origin);
  const url::Origin site_origin = url::Origin::Create(site_url);
  if (!IsolatedOriginUtil::IsValidIsolatedOrigin(site_origin)) {
    return false;
  }

  const bool creator_requests_coop =
      creator_site_info.does_site_request_dedicated_process_for_coop() ||
      creator_dip_isolated_without_oac;
  if (creator_requests_coop && effective_creator_origin.has_value() &&
      SiteInfo::GetSiteForOrigin(*effective_creator_origin) == site_url) {
    return true;
  }

  if (SiteIsolationPolicy::UseDedicatedProcessesForAllSites() ||
      !SiteIsolationPolicy::IsSiteIsolationForCOOPEnabled()) {
    return false;
  }

  auto* policy = ChildProcessSecurityPolicyImpl::GetInstance();
  const bool isolated_in_creator_bi =
      policy
          ->GetMatchingProcessIsolatedOriginFromLegacyOriginList(
              creator_isolation_context, site_origin, site_url)
          .has_value();
  const bool isolated_in_fresh_bi =
      policy
          ->GetMatchingProcessIsolatedOriginFromLegacyOriginList(
              IsolationContext(browser_context), site_origin, site_url)
          .has_value();
  return isolated_in_creator_bi && !isolated_in_fresh_bi;
}

}  // namespace

SharedWorkerServiceImpl::SharedWorkerServiceImpl(
    StoragePartitionImpl* storage_partition,
    scoped_refptr<ServiceWorkerContextWrapper> service_worker_context)
    : storage_partition_(storage_partition),
      service_worker_context_(std::move(service_worker_context)) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
}

SharedWorkerServiceImpl::~SharedWorkerServiceImpl() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

  // Note: This ideally should dchecks that |worker_hosts_| is empty,
  // but some tests do not tear down everything correctly.
  worker_hosts_.clear();
}

void SharedWorkerServiceImpl::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void SharedWorkerServiceImpl::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void SharedWorkerServiceImpl::EnumerateSharedWorkers(Observer* observer) {
  for (const auto& host : worker_hosts_) {
    observer->OnWorkerCreated(host->token(), host->GetProcessHost()->GetID(),
                              host->GetWorkerStorageKey().origin(),
                              host->GetDevToolsToken());
    if (host->started()) {
      observer->OnFinalResponseURLDetermined(host->token(),
                                             host->final_response_url());
    }
  }
}

bool SharedWorkerServiceImpl::TerminateWorker(
    const GURL& url,
    const std::string& name,
    const blink::StorageKey& storage_key,
    const blink::mojom::SharedWorkerSameSiteCookies same_site_cookies) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

  SharedWorkerHost* worker_host =
      FindMatchingSharedWorkerHost(url, name, storage_key, same_site_cookies);
  if (worker_host) {
    DestroyHost(worker_host);
    return true;
  }

  return false;
}

void SharedWorkerServiceImpl::TerminateWorkersForStorageKey(
    const blink::StorageKey& storage_key) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);

  // Collect matching hosts first because DestroyHost() mutates `worker_hosts_`.
  std::vector<SharedWorkerHost*> hosts_to_destroy;
  for (const auto& host : worker_hosts_) {
    if (host->instance().creator_storage_key() == storage_key) {
      hosts_to_destroy.push_back(host.get());
    }
  }
  for (SharedWorkerHost* host : hosts_to_destroy) {
    DestroyHost(host);
  }
}

void SharedWorkerServiceImpl::Shutdown() {
  worker_hosts_.clear();
  shared_worker_hosts_.clear();
}

void SharedWorkerServiceImpl::SetURLLoaderFactoryForTesting(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory) {
  url_loader_factory_override_ = std::move(url_loader_factory);
}

void SharedWorkerServiceImpl::ConnectToWorker(
    GlobalRenderFrameHostId client_render_frame_host_id,
    blink::mojom::SharedWorkerInfoPtr info,
    mojo::PendingRemote<blink::mojom::SharedWorkerClient> client,
    blink::mojom::SharedWorkerCreationContextType creation_context_type,
    const blink::MessagePortChannel& message_port,
    scoped_refptr<network::SharedURLLoaderFactory> blob_url_loader_factory,
    std::optional<blink::StorageKey> storage_key_override) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

  RenderFrameHostImpl* render_frame_host =
      RenderFrameHostImpl::FromID(client_render_frame_host_id);
  if (!render_frame_host) {
    // TODO(crbug.com/40340498): Support the case where the requester is a
    // worker (i.e., nested worker).
    ScriptLoadFailed(std::move(client), /*error_message=*/"");
    return;
  }

  // A WebContents created with PrivilegedParams may forbid shared workers.
  // Shared worker matching ignores SiteInstance, so a shared instance would
  // bridge the privileged/ordinary process boundary; disallow it when the
  // requesting frame's WebContents opts out.
  if (WebContentsImpl* web_contents =
          WebContentsImpl::FromRenderFrameHostImpl(render_frame_host)) {
    const std::optional<WebContents::PrivilegedParams>& privileged_params =
        web_contents->privileged_params();
    if (privileged_params && privileged_params->disallow_shared_workers) {
      ScriptLoadFailed(std::move(client), /*error_message=*/"");
      return;
    }
  }

  // We always use the render_frame_host storage key here as it doesn't matter
  // if the storage key has been overridden, kAll access is always denied in
  // third-party contexts.
  if (render_frame_host->GetStorageKey().IsThirdPartyContext() &&
      info->same_site_cookies !=
          blink::mojom::SharedWorkerSameSiteCookies::kNone) {
    // Only first-party contexts can request SameSite Strict and Lax cookies.
    ScriptLoadFailed(std::move(client), /*error_message=*/"");
    return;
  }

  // If the enterprise policy disables the extended lifetime feature, we should
  // disable it.
  if (info->extended_lifetime &&
      !GetContentClient()->browser()->AllowSharedWorkerExtendedLifetime(
          render_frame_host->GetBrowserContext())) {
    info->extended_lifetime = false;
  }

  // If we are overriding the storage key it must be to a first-party context
  // version of the storage key in the `render_frame_host`.
  CHECK(!storage_key_override ||
        (storage_key_override->IsFirstPartyContext() &&
         (storage_key_override->origin() ==
          render_frame_host->GetStorageKey().origin())));
  std::optional<blink::StorageKey> fallback_storage_key;
  const blink::StorageKey& storage_key =
      storage_key_override
          ? *storage_key_override
          : fallback_storage_key.emplace(render_frame_host->GetStorageKey());

  // Ensure that the requesting process can access data for the storage key's
  // origin before connecting to or creating a shared worker.
  if (!ChildProcessSecurityPolicyImpl::GetInstance()->CanAccessDataForOrigin(
          render_frame_host->GetProcess()->GetID().value(),
          storage_key.origin())) {
    ScriptLoadFailed(std::move(client), /*error_message=*/"");
    return;
  }

  if (base::FeatureList::IsEnabled(
          features::kEnforceSharedWorkerSameOriginCheck) &&
      !info->url.SchemeIs(url::kDataScheme)) {
    url::Origin script_origin = url::Origin::Create(info->url);
    if (storage_key.origin() != script_origin) {
      if (storage_key.origin().opaque() &&
          storage_key.origin().GetTupleOrPrecursorTupleIfOpaque() ==
              script_origin.GetTupleOrPrecursorTupleIfOpaque()) {
        // Match found via precursor.
      } else {
        constexpr char kIsolatedAppScheme[] = "isolated-app";
        constexpr char kExtensionScheme[] = "chrome-extension";
        if (storage_key.origin().scheme() == kIsolatedAppScheme ||
            storage_key.origin().scheme() == kExtensionScheme ||
            script_origin.scheme() == kIsolatedAppScheme ||
            script_origin.scheme() == kExtensionScheme) {
          bad_message::ReceivedBadMessage(
              render_frame_host->GetProcess(),
              bad_message::SWSI_CROSS_ORIGIN_SCRIPT_URL);
          return;
        }
      }
    }
  }

  // Enforce same-origin policy.
  // data: URLs are not considered a different origin.
  bool is_cross_origin = !info->url.SchemeIs(url::kDataScheme) &&
                         url::Origin::Create(info->url) != storage_key.origin();
  if (is_cross_origin &&
      !GetContentClient()->browser()->DoesSchemeAllowCrossOriginSharedWorker(
          storage_key.origin().scheme())) {
    ScriptLoadFailed(std::move(client), /*error_message=*/"");
    return;
  }

  if (base::FeatureList::IsEnabled(
          blink::features::kPermissionsPolicyForSharedWorkers)) {
    // The shared worker cannot be delegated any features that the creator
    // context cannot delegate to the worker's origin. This check is already
    // performed in the renderer, so it should never fail for a well-behaving
    // renderer process.
    const network::PermissionsPolicy* creator_permissions_policy =
        render_frame_host->GetPermissionsPolicy();
    CHECK(creator_permissions_policy);
    const url::Origin worker_origin =
        info->url.SchemeIs(url::kDataScheme)
            ? storage_key.origin().DeriveNewOpaqueOrigin()
            : storage_key.origin();
    for (size_t i = 0; i < network::kPermissionsPolicyFeaturesBitsetSize; ++i) {
      const auto feature =
          static_cast<network::mojom::PermissionsPolicyFeature>(i);
      if (info->permissions_policy.Contains(feature) &&
          !creator_permissions_policy->CanDelegateFeatureToOrigin(
              feature, worker_origin)) {
        mojo::ReportBadMessage("SWH_INVALID_PERMISSIONS_POLICY");
        return;
      }
    }
  }

  const base::WeakPtr<SharedWorkerServiceImpl> weak_this =
      weak_factory_.GetWeakPtr();
  const WeakDocumentPtr weak_document = render_frame_host->GetWeakDocumentPtr();

  // TODO(crbug.com/379869738) Remove GetUnsafeValue.
  const bool allow_shared_worker =
      GetContentClient()->browser()->AllowSharedWorker(
          info->url, render_frame_host->ComputeSiteForCookies(),
          render_frame_host->frame_tree()
              ->GetMainFrame()
              ->GetLastCommittedOrigin(),
          info->options->name, storage_key, info->same_site_cookies,
          render_frame_host->GetBrowserContext(),
          client_render_frame_host_id.child_id.GetUnsafeValue(),
          client_render_frame_host_id.frame_routing_id);
  // `AllowSharedWorker()` may synchronously trigger UI updates, navigation, or
  // frame/service teardown. Re-verify that both this service and the requesting
  // document are still valid before continuing.
  if (!allow_shared_worker || !weak_this) {
    ScriptLoadFailed(std::move(client), /*error_message=*/"");
    return;
  }

  render_frame_host =
      RenderFrameHostImpl::From(weak_document.AsRenderFrameHostIfValid());
  if (!render_frame_host ||
      RenderFrameHostImpl::FromID(client_render_frame_host_id) !=
          render_frame_host) {
    ScriptLoadFailed(std::move(client), /*error_message=*/"");
    return;
  }

  blink::mojom::SharedWorkerCreationContextType browser_derived_context_type =
      render_frame_host->policy_container_host()
              ->policies()
              .is_web_secure_context
          ? blink::mojom::SharedWorkerCreationContextType::kSecure
          : blink::mojom::SharedWorkerCreationContextType::kNonsecure;

  // Log discrepancies between the renderer-supplied creation context type and
  // the browser-derived one.
  SharedWorkerCreationContextTypeMismatch mismatch_value =
      [creation_context_type, browser_derived_context_type]() {
        using TypeMismatch = SharedWorkerCreationContextTypeMismatch;
        using ContextType = blink::mojom::SharedWorkerCreationContextType;
        if (creation_context_type == browser_derived_context_type) {
          return TypeMismatch::kMatch;
        }
        return (creation_context_type == ContextType::kSecure)
                   ? TypeMismatch::kMismatchRendererSecureBrowserNonsecure
                   : TypeMismatch::kMismatchRendererNonsecureBrowserSecure;
      }();

  base::UmaHistogramEnumeration(
      "Content.SharedWorker.CreationContextTypeMismatch", mismatch_value);

  if (base::FeatureList::IsEnabled(
          features::kSharedWorkerSecureContextDerivationFromBrowser)) {
    creation_context_type = browser_derived_context_type;
  }

  auto* site_instance = render_frame_host->GetSiteInstance();
  if (!site_instance) {
    ScriptLoadFailed(std::move(client), /*error_message=*/"");
    return;
  }

  if (base::FeatureList::IsEnabled(
          kSharedWorkerSiteInstanceFromCreatorOrigin) &&
      !CanCreatorProcessCreateSharedWorker(render_frame_host->GetProcess(),
                                           site_instance->GetSiteInfo(),
                                           storage_key.origin())) {
    ScriptLoadFailed(std::move(client), /*error_message=*/"");
    return;
  }

  SharedWorkerHost* host = FindMatchingSharedWorkerHost(
      info->url, info->options->name, storage_key, info->same_site_cookies);
  if (host) {
    // TODO(crbug.com/413207418): revise ScriptLoadFailed() to use enum.

    // Non-secure contexts cannot connect to secure workers, and secure contexts
    // cannot connect to non-secure workers:
    if (host->instance().creation_context_type() != creation_context_type) {
      ScriptLoadFailed(std::move(client), /*error_message=*/"");
      return;
    }
    // If extended_lifetime does not match, raise.
    // See: https://github.com/whatwg/html/issues/10997#issuecomment-2791533299
    if (host->instance().extended_lifetime() != info->extended_lifetime) {
      ScriptLoadFailed(
          std::move(client),
          "Failed to connect an existing shared worker because the "
          "extendedLifetime given on the SharedWorker constructor doesn't "
          "match the existing shared worker's extendedLifetime.");
      return;
    }
    if (base::FeatureList::IsEnabled(
            blink::features::kPermissionsPolicyForSharedWorkers)) {
      if (host->instance().allow_parameter() != info->permissions_policy) {
        ScriptLoadFailed(
            std::move(client),
            "Failed to connect an existing shared worker because the allow "
            "given on the SharedWorker constructor doesn't match the existing "
            "shared worker's allow.");
        return;
      }
    }
    // Step 11.4: "If worker global scope is not null, then check if worker
    // global scope's type and credentials match the options values. If not,
    // queue a task to fire an event named error and abort these steps."
    // https://html.spec.whatwg.org/C/#dom-sharedworker
    if (host->instance().script_type() != info->options->type ||
        host->instance().credentials_mode() != info->options->credentials) {
      ScriptLoadFailed(
          std::move(client),
          "Failed to connect an existing shared worker because the type or "
          "credentials given on the SharedWorker constructor doesn't match "
          "the existing shared worker's type or credentials.");
      return;
    }

    host->AddClient(std::move(client), client_render_frame_host_id,
                    message_port);
    return;
  }

  // Could not find an existing SharedWorkerHost to reuse. Create a new one.

  // Get a storage domain.
  auto partition_domain = site_instance->GetPartitionDomain(storage_partition_);
  bool is_opaque_origin_enabled =
      GetContentClient()->browser()->IsDataUrlInWebWorkerOpaqueOriginEnabled(
          render_frame_host->GetBrowserContext());

  blink::StorageKey worker_storage_key = CalculateWorkerStorageKey(
      info->url, storage_key, is_opaque_origin_enabled);
  url::Origin renderer_origin = CalculateWorkerRendererOrigin(
      info->url, worker_storage_key, is_opaque_origin_enabled);

  SharedWorkerInstance instance(
      info->url, info->options->type, info->options->credentials,
      info->options->name, storage_key, worker_storage_key, renderer_origin,
      creation_context_type, info->same_site_cookies, info->extended_lifetime,
      info->permissions_policy);
  host = CreateWorker(
      *render_frame_host, instance, std::move(info->content_security_policies),
      std::move(info->outside_fetch_client_settings_object),
      std::move(info->outside_settings_reporter), partition_domain,
      message_port, std::move(blob_url_loader_factory), storage_key_override);
  if (!host) {
    ScriptLoadFailed(std::move(client), /*error_message=*/"");
    return;
  }
  host->AddClient(std::move(client), client_render_frame_host_id, message_port);
}

SharedWorkerHost* SharedWorkerServiceImpl::GetSharedWorkerHostFromToken(
    const blink::SharedWorkerToken& worker_token) const {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  auto it = shared_worker_hosts_.find(worker_token);
  if (it == shared_worker_hosts_.end()) {
    return nullptr;
  }
  return it->second;
}

void SharedWorkerServiceImpl::DestroyHost(SharedWorkerHost* host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(host, base::NotFatalUntil::M160);
  shared_worker_hosts_.erase(host->token());
  worker_hosts_.erase(worker_hosts_.find(host));
}

void SharedWorkerServiceImpl::NotifyWorkerCreated(
    const blink::SharedWorkerToken& token,
    ChildProcessId worker_process_id,
    const url::Origin& security_origin,
    const base::UnguessableToken& dev_tools_token) {
  for (Observer& observer : observers_) {
    observer.OnWorkerCreated(token, worker_process_id, security_origin,
                             dev_tools_token);
  }
}

void SharedWorkerServiceImpl::NotifyBeforeWorkerDestroyed(
    const blink::SharedWorkerToken& token) {
  for (Observer& observer : observers_) {
    observer.OnBeforeWorkerDestroyed(token);
  }
}

void SharedWorkerServiceImpl::NotifyClientAdded(
    const blink::SharedWorkerToken& token,
    GlobalRenderFrameHostId client_render_frame_host_id) {
  auto insertion_result = shared_worker_client_counts_.insert(
      {{token, client_render_frame_host_id}, 0});

  int& count = insertion_result.first->second;
  ++count;

  // Only notify if this is the first time that this frame connects to that
  // shared worker.
  if (insertion_result.second) {
    for (Observer& observer : observers_) {
      observer.OnClientAdded(token, client_render_frame_host_id);
    }
  }
}

void SharedWorkerServiceImpl::NotifyClientRemoved(
    const blink::SharedWorkerToken& token,
    GlobalRenderFrameHostId client_render_frame_host_id) {
  auto it = shared_worker_client_counts_.find(
      std::make_pair(token, client_render_frame_host_id));
  CHECK(it != shared_worker_client_counts_.end());

  int& count = it->second;
  CHECK_GT(count, 0, base::NotFatalUntil::M160);
  --count;

  // Only notify if there are no longer any active connections from this frame
  // to that shared worker.
  if (count == 0) {
    shared_worker_client_counts_.erase(it);
    for (Observer& observer : observers_) {
      observer.OnClientRemoved(token, client_render_frame_host_id);
    }
  }
}

SharedWorkerHost* SharedWorkerServiceImpl::CreateWorker(
    RenderFrameHostImpl& creator,
    const SharedWorkerInstance& instance,
    std::vector<network::mojom::ContentSecurityPolicyPtr>
        content_security_policies,
    blink::mojom::FetchClientSettingsObjectPtr
        outside_fetch_client_settings_object,
    mojo::PendingRemote<blink::mojom::OutsideContextCSPViolationReporter>
        outside_settings_reporter,
    const std::string& storage_domain,
    const blink::MessagePortChannel& message_port,
    scoped_refptr<network::SharedURLLoaderFactory> blob_url_loader_factory,
    const std::optional<blink::StorageKey>& storage_key_override) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(!blob_url_loader_factory || instance.url().SchemeIsBlob(),
        base::NotFatalUntil::M160);

  StoragePartitionImpl* partition =
      static_cast<StoragePartitionImpl*>(creator.GetStoragePartition());

  // Use the `creator`'s SiteInstance by default, but if that SiteInstance is
  // cross-origin-isolated, create a new non-isolated SiteInstance for the
  // worker. This is because we have to assume the worker is non-isolated
  // because we don't know its COEP header.
  // Note that Isolated Web Apps are exempt from this restriction as all IWA
  // pages are served with COEP of `require-corp` by default.
  //
  // TODO(crbug.com/40122193): Move process allocation to after the
  // script is loaded so that the process allocation can take COEP header into
  // account.
  scoped_refptr<SiteInstanceImpl> site_instance = creator.GetSiteInstance();
  const std::optional<url::Origin> effective_creator_origin =
      GetNonOpaqueOrPrecursorOrigin(instance.creator_storage_key().origin());
  const url::Origin script_origin = url::Origin::Create(instance.url());
  const bool preserve_creator_isolation =
      base::FeatureList::IsEnabled(kSharedWorkerSiteInstanceFromCreatorOrigin);
  // Verify that the creator's process is eligible before using
  // `effective_creator_origin` to allocate a non-isolated SiteInstance (or
  // hosting the worker in the creator's process). Processes locked to e.g.
  // sandboxed, PDF, error-page, data:, blob:null/, or opaque COI contexts—as
  // well as precursorless opaque creators or unlocked processes that have not
  // committed the non-opaque precursor origin—must not allocate a worker
  // SiteInstance for that precursor or leave their restricted process boundary.
  if (preserve_creator_isolation &&
      !CanCreatorProcessCreateSharedWorker(
          creator.GetProcess(), site_instance->GetSiteInfo(),
          instance.creator_storage_key().origin())) {
    return nullptr;
  }
  if (site_instance->IsCrossOriginIsolated()) {
    const SiteInfo& creator_site_info = site_instance->GetSiteInfo();
    const IsolationContext& creator_isolation_context =
        site_instance->GetIsolationContext();

    // data: and cross-origin worker URLs lack the creator's origin in the URL
    // itself; key the new non-isolated SiteInstance on the creator's origin so
    // it retains the creator's site/origin lock under partial Site Isolation.
    const bool use_creator_origin_for_site_instance =
        preserve_creator_isolation && !creator_site_info.IsSandboxed() &&
        effective_creator_origin.has_value() &&
        (instance.url().SchemeIs(url::kDataScheme) ||
         script_origin != *effective_creator_origin);
    const GURL url_for_site_instance = use_creator_origin_for_site_instance
                                           ? effective_creator_origin->GetURL()
                                           : instance.url();
    const url::Origin target_origin = use_creator_origin_for_site_instance
                                          ? *effective_creator_origin
                                          : script_origin;

    std::optional<OriginAgentClusterIsolationState> oac_header_request;
    bool requests_coop_isolation = false;
    if (preserve_creator_isolation) {
      const bool creator_dip_isolated =
          IsCreatorCrossOriginIsolatedThroughDip(creator_site_info) &&
          effective_creator_origin.has_value() &&
          target_origin == *effective_creator_origin;
      oac_header_request = ComputeInheritedOacRequest(
          partition->browser_context(), creator_site_info,
          creator_isolation_context, target_origin, creator_dip_isolated);
      requests_coop_isolation = ShouldPreserveCoopSiteIsolation(
          partition->browser_context(), creator_site_info,
          creator_isolation_context, effective_creator_origin, target_origin,
          creator_dip_isolated && !oac_header_request.has_value());
    }

    site_instance = SiteInstanceImpl::CreateForUrlInfo(
        partition->browser_context(),
        UrlInfo(
            UrlInfoInit(url_for_site_instance)
                .WithOACHeaderRequest(oac_header_request)
                .WithCOOPSiteIsolation(requests_coop_isolation)
                .WithStoragePartitionConfig(partition->GetConfig())
                .WithWebExposedIsolationInfo(
                    SiteIsolationPolicy::ShouldUrlUseApplicationIsolationLevel(
                        partition->browser_context(), instance.url())
                        ? WebExposedIsolationInfo::CreateIsolatedApplication(
                              url::Origin::Create(instance.url()))
                        : WebExposedIsolationInfo::CreateNonIsolated())),
        partition->IsGuest(), creator_isolation_context.is_fenced(),
        site_instance->IsFixedStoragePartition());
  }

  RenderProcessHost* worker_process_host = site_instance->GetOrCreateProcess(
      ProcessAllocationContext{ProcessAllocationSource::kSharedWorker});
  CHECK(worker_process_host, base::NotFatalUntil::M160);
  CHECK(worker_process_host->InSameStoragePartition(partition),
        base::NotFatalUntil::M160);

  if (!worker_process_host->Init()) {
    DVLOG(1) << "Couldn't start a new process for shared worker.";
    return nullptr;
  }

  if (effective_creator_origin.has_value() && preserve_creator_isolation &&
      !CanWorkerProcessHostOrigin(worker_process_host,
                                  *effective_creator_origin)) {
    return nullptr;
  }

  // Workers created via `StorageAccessHandle.SharedWorker()` pass a
  // `storage_key_override`, and their requests are eligible to use the
  // storage-access grant.
  net::StorageAccessApiStatus storage_access_api_status =
      storage_key_override.has_value()
          ? net::StorageAccessApiStatus::kAccessViaAPI
          : net::StorageAccessApiStatus::kNone;

  base::flat_set<url::Origin> creator_cos_scope_ceiling;
  if (base::FeatureList::IsEnabled(blink::features::kCrossOriginStorage)) {
    if (creator.lifecycle_state() !=
            RenderFrameHostImpl::LifecycleStateImpl::kSpeculative &&
        creator.lifecycle_state() !=
            RenderFrameHostImpl::LifecycleStateImpl::kPendingCommit &&
        creator.GetLastCommittedURL().SchemeIsHTTPOrHTTPS()) {
      if (const network::mojom::URLResponseHead* response =
              creator.GetLastResponseHead()) {
        creator_cos_scope_ceiling =
            ParseCrossOriginStorageAllowOrigin(response->headers.get());
      }
    }
  }

  // Create the host. We need to do this even before starting the worker,
  // because we are about to bounce to the IO thread. If another ConnectToWorker
  // request arrives in the meantime, it finds and reuses the host instead of
  // creating a new host and therefore new SharedWorker thread.
  auto insertion_result =
      worker_hosts_.insert(std::make_unique<SharedWorkerHost>(
          this, instance, std::move(site_instance),
          std::move(content_security_policies),
          creator.policy_container_host()->Clone(), storage_access_api_status,
          std::move(creator_cos_scope_ceiling), creator.GetWeakDocumentPtr()));
  CHECK(insertion_result.second, base::NotFatalUntil::M160);
  SharedWorkerHost* host = insertion_result.first->get();
  shared_worker_hosts_[host->token()] = host;

  base::WeakPtr<ServiceWorkerClient> parent_service_worker_client =
      creator.GetLastCommittedServiceWorkerClient();
  if (parent_service_worker_client &&
      !service_worker_security_utils::
          AreOriginsCompatibleForServiceWorkerClient(
              instance.creator_storage_key().origin(),
              parent_service_worker_client->key().origin())) {
    parent_service_worker_client = nullptr;
  }
  std::string fetch_event_client_id;
  if (parent_service_worker_client) {
    fetch_event_client_id = parent_service_worker_client->client_uuid();
  }

  auto service_worker_handle =
      std::make_unique<ServiceWorkerMainResourceHandle>(
          storage_partition_->GetServiceWorkerContext(), base::DoNothing(),
          std::move(fetch_event_client_id),
          std::move(parent_service_worker_client));
  auto* service_worker_handle_raw = service_worker_handle.get();
  host->SetServiceWorkerHandle(std::move(service_worker_handle));

  // Set the credentials mode for worker script fetch based on the script type
  // For classic worker scripts, always use "same-origin" credentials mode.
  // https://html.spec.whatwg.org/C/#fetch-a-classic-worker-script
  // For module worker script, use the credentials mode on WorkerOptions.
  // https://html.spec.whatwg.org/C/#fetch-a-module-worker-script-tree
  const auto credentials_mode =
      instance.script_type() == blink::mojom::ScriptType::kClassic
          ? network::mojom::CredentialsMode::kSameOrigin
          : instance.credentials_mode();

  const url::Origin& worker_origin = script_origin;
  if (worker_origin.opaque() || !preserve_creator_isolation ||
      CanWorkerProcessHostOrigin(worker_process_host, worker_origin)) {
    ChildProcessSecurityPolicyImpl::GetInstance()->AddCommittedOrigin(
        worker_process_host->GetID().value(), worker_origin);
  }

  base::WeakPtr<SharedWorkerHost> weak_host = host->AsWeakPtr();
  // Cloning before std::move() so that the object can be used in two functions.
  auto cloned_outside_fetch_client_settings_object =
      outside_fetch_client_settings_object.Clone();

  // TODO(mmenke): The site-for-cookies and NetworkAnonymizationKey arguments
  // leak data across NetworkIsolationKeys and allow same-site cookies to be
  // sent in cross-site contexts. Fix this. Also, we should probably use
  // `host->instance().creator_storage_key().origin()` instead of
  // `worker_origin`, see following DCHECK.
  DCHECK(host->instance().url().SchemeIs(url::kDataScheme) ||
         GetContentClient()->browser()->DoesSchemeAllowCrossOriginSharedWorker(
             host->instance().creator_storage_key().origin().scheme()) ||
         worker_origin == host->instance().creator_storage_key().origin())
      << worker_origin << " and "
      << host->instance().creator_storage_key().origin()
      << " should be the same.";

  const blink::web_pref::WebPreferences& prefs =
      creator.GetOrCreateWebPreferences();
  bool file_url_support = DoesCreatorAllowFileUrlSupport(
      host->instance().creator_storage_key().origin(), [&]() { return &prefs; },
      /*creator_worker_has_file_url_support=*/false);
  host->set_file_url_support(file_url_support);
  const bool allows_cross_origin_by_web_prefs =
      DoesWebPreferencesAllowCrossOriginWorkerScript(
          host->GetWorkerStorageKey().origin(), prefs);

  WorkerScriptFetcher::CreateAndStart(
      worker_process_host->GetDeprecatedID(), host->token(),
      host->instance().url(), creator, &creator, /*creator_worker=*/nullptr,
      host->RequiresCrossSiteRequestForCookies()
          ? net::SiteForCookies()
          : host->instance().creator_storage_key().ToNetSiteForCookies(),
      host->instance().creator_storage_key().origin(),
      host->GetWorkerStorageKey(),
      host->ComputeIsolationInfoForNetworkRequest(
          /*is_websocket_request=*/false),
      creator.BuildClientSecurityStateForWorkers(), credentials_mode,
      std::move(outside_fetch_client_settings_object),
      network::mojom::RequestDestination::kSharedWorker, file_url_support,
      service_worker_context_, service_worker_handle_raw,
      std::move(blob_url_loader_factory), url_loader_factory_override_,
      storage_partition_, storage_domain, host->GetDevToolsToken(),
      host->RequiresCrossSiteRequestForCookies(), storage_access_api_status,
      host->network_restrictions_id(), creator.GetNetworkRestrictionsID(),
      host->creator_policies().Clone(),
      base::BindOnce(&SharedWorkerServiceImpl::StartWorker,
                     weak_factory_.GetWeakPtr(), weak_host, message_port,
                     std::move(cloned_outside_fetch_client_settings_object),
                     std::move(outside_settings_reporter), file_url_support,
                     allows_cross_origin_by_web_prefs));

  // Ensures that WorkerScriptFetcher::CreateAndStart() doesn't synchronously
  // destroy the SharedWorkerHost.
  CHECK(weak_host, base::NotFatalUntil::M160);

  return host;
}

void SharedWorkerServiceImpl::StartWorker(
    base::WeakPtr<SharedWorkerHost> host,
    const blink::MessagePortChannel& message_port,
    blink::mojom::FetchClientSettingsObjectPtr
        outside_fetch_client_settings_object,
    mojo::PendingRemote<blink::mojom::OutsideContextCSPViolationReporter>
        outside_settings_reporter,
    bool file_url_support,
    bool allows_cross_origin_by_web_prefs,
    std::optional<WorkerScriptFetcherResult> result) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

  // The host may already be gone if something forcibly terminated the worker
  // before it could start (e.g., in tests, a UI action or the renderer process
  // is gone). Just fail.
  if (!host) {
    return;
  }

  // If the script fetcher failed to load the shared worker's main script,
  // terminate the worker.
  if (!result) {
    DestroyHost(host.get());
    return;
  }

  // Also drop this request if the worker has no clients. This is possible if
  // the frame that caused this worker to be created was deleted between the
  // CreateWorker() and StartWorker() calls. Doing so avoids starting a shared
  // worker and immediately stopping it because its sole client is already being
  // torn down.
  host->PruneNonExistentClients();
  if (!host->HasClients()) {
    DestroyHost(host.get());
    return;
  }

  if (host->ShouldRestrictCreatorOriginForProcess()) {
    DestroyHost(host.get());
    return;
  }

  // The final response URL is derived from data that may have been supplied by
  // a renderer (e.g., via the URL list of a service worker provided response),
  // so make sure the worker process is allowed to commit it before adopting it
  // as this worker's URL.
  //
  // Only grant commit permissions if the URL is same-origin with the worker's
  // expected origin (e.g. for Isolated Web Apps or extensions).
  if (host->GetWorkerStorageKey().origin().IsSameOriginWith(
          result->final_response_url)) {
    ChildProcessSecurityPolicyImpl::GetInstance()->GrantCommitURL(
        host->GetProcessHost()->GetDeprecatedID(), result->final_response_url);
  } else {
    const bool was_fetched_via_service_worker =
        result->main_script_load_params &&
        result->main_script_load_params->response_head &&
        result->main_script_load_params->response_head
            ->was_fetched_via_service_worker;
    if (!IsCrossOriginWorkerResponseAllowed(
            host->GetWorkerStorageKey().origin(), host->instance().url(),
            result->final_response_url,
            {
                .worker_type = WorkerScriptType::kSharedWorker,
                .renderer_origin_is_opaque =
                    host->instance().renderer_origin().opaque(),
                .was_fetched_via_service_worker =
                    was_fetched_via_service_worker,
                .file_url_support = file_url_support,
                .allows_cross_origin_by_web_prefs =
                    allows_cross_origin_by_web_prefs,
            },
            storage_partition_->browser_context())) {
      DestroyHost(host.get());
      return;
    }
  }
  if (!ChildProcessSecurityPolicyImpl::GetInstance()->CanCommitURL(
          host->GetProcessHost()->GetID(), result->final_response_url)) {
    DestroyHost(host.get());
    return;
  }

  // Get the factory used to instantiate the new shared worker instance in
  // the target process.
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  host->GetProcessHost()->BindReceiver(
      factory.InitWithNewPipeAndPassReceiver());

  const GURL final_response_url = result->final_response_url;
  host->Start(std::move(factory),
              std::move(outside_fetch_client_settings_object),
              std::move(outside_settings_reporter),
              GetContentClient()->browser(), std::move(*result));
  for (Observer& observer : observers_) {
    observer.OnFinalResponseURLDetermined(host->token(), final_response_url);
  }
}

SharedWorkerHost* SharedWorkerServiceImpl::FindMatchingSharedWorkerHost(
    const GURL& url,
    const std::string& name,
    const blink::StorageKey& storage_key,
    const blink::mojom::SharedWorkerSameSiteCookies same_site_cookies) {
  for (auto& host : worker_hosts_) {
    if (host->instance().Matches(url, name, storage_key, same_site_cookies)) {
      return host.get();
    }
  }
  return nullptr;
}

// static
void SharedWorkerServiceImpl::ScriptLoadFailed(
    mojo::PendingRemote<blink::mojom::SharedWorkerClient> client,
    const std::string& error_message) {
  mojo::Remote<blink::mojom::SharedWorkerClient> remote_client(
      std::move(client));
  remote_client->OnScriptLoadFailed(error_message);
}

bool SharedWorkerServiceImpl::EvictBFCachedClientsIfLastActive(
    RenderFrameHostImpl* render_frame_host) {
  TRACE_EVENT0("navigation",
               "SharedWorkerServiceImpl::EvictBFCachedClientsIfLastActive");
  base::ElapsedTimer timer;
  bool was_last_active_for_any_worker = false;
  RenderFrameHostImpl* const client_main_frame =
      render_frame_host->GetOutermostMainFrame();

  for (const auto& host : worker_hosts_) {
    if (host && host->ContainsClient(render_frame_host) &&
        host->EvictBFCachedClientsIfLastActive(client_main_frame)) {
      was_last_active_for_any_worker = true;
    }
  }
  base::UmaHistogramTimes("Content.SharedWorker.Service.LastClientCheckTime",
                          timer.Elapsed());
  return was_last_active_for_any_worker;
}

void SharedWorkerServiceImpl::OnClientStateChanged(
    RenderFrameHostImpl* render_frame_host) {
  // Notify all workers that have this frame as a client.
  for (const auto& host : worker_hosts_) {
    if (host->ContainsClient(render_frame_host)) {
      host->OnClientStateChanged();
    }
  }
}

}  // namespace content
