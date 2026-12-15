// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/worker_host/worker_util.h"

#include <algorithm>

#include "base/check.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/function_ref.h"
#include "content/browser/agent_cluster_key.h"
#include "content/browser/process_lock.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/browser/site_info.h"
#include "content/common/features.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/shared_cors_origin_access_list.h"
#include "content/public/common/child_process_id.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "services/network/public/cpp/cors/origin_access_list.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/blink/public/mojom/storage_key/ancestor_chain_bit.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"
#include "url/url_constants.h"
#include "url/url_util.h"

namespace content {

BASE_FEATURE(kSharedWorkerSiteInstanceFromCreatorOrigin,
             base::FEATURE_ENABLED_BY_DEFAULT);

blink::StorageKey DeriveOpaqueStorageKey(const blink::StorageKey& storage_key) {
  url::Origin opaque_origin = storage_key.origin().DeriveNewOpaqueOrigin();
  if (storage_key.nonce()) {
    return blink::StorageKey::CreateWithNonce(opaque_origin,
                                              storage_key.nonce().value());
  }
  return blink::StorageKey::Create(opaque_origin, storage_key.top_level_site(),
                                   blink::mojom::AncestorChainBit::kCrossSite);
}

namespace {

bool IsCrossOriginSharedWorkerAllowedByScheme(const url::Origin& worker_origin,
                                              const GURL& target_url) {
  if (!GetContentClient()->browser()->DoesSchemeAllowCrossOriginSharedWorker(
          worker_origin.scheme())) {
    return false;
  }
  if (base::FeatureList::IsEnabled(
          features::kEnforceSharedWorkerSameOriginCheck)) {
    constexpr char kIsolatedAppScheme[] = "isolated-app";
    constexpr char kExtensionScheme[] = "chrome-extension";
    const url::Origin target_origin = url::Origin::Create(target_url);
    if (worker_origin.scheme() == kIsolatedAppScheme ||
        worker_origin.scheme() == kExtensionScheme ||
        target_origin.scheme() == kIsolatedAppScheme ||
        target_origin.scheme() == kExtensionScheme) {
      return false;
    }
  }
  return true;
}

bool IsOriginAllowedByCorsAccessList(const url::Origin& source_origin,
                                     const GURL& target_url,
                                     BrowserContext* browser_context) {
  if (!browser_context || !browser_context->GetSharedCorsOriginAccessList()) {
    return false;
  }
  return browser_context->GetSharedCorsOriginAccessList()
             ->GetOriginAccessList()
             .CheckAccessState(source_origin, target_url) ==
         network::cors::OriginAccessList::AccessState::kAllowed;
}

bool DoesOpaqueWorkerOriginMatchPrecursor(const url::Origin& worker_origin,
                                          const GURL& target_url) {
  DCHECK(worker_origin.opaque());
  const url::SchemeHostPort& worker_precursor =
      worker_origin.GetTupleOrPrecursorTupleIfOpaque();
  if (!worker_precursor.IsValid()) {
    return false;
  }
  return worker_precursor ==
         url::Origin::Create(target_url).GetTupleOrPrecursorTupleIfOpaque();
}

// Matches `BlobURLStoreImpl::BlobUrlIsValid` for `blob:` URLs minted by local
// schemes (such as `file://` or `content://`, where Blink serializes the
// origin as `"null"` when local file access is blocked), opaque-origin
// contexts, or workers with an opaque `renderer_origin` when
// `kDataUrlWorkerOpaqueOrigin` is disabled.
bool IsCrossOriginBlobWorkerAllowed(const url::Origin& worker_origin,
                                    bool renderer_origin_is_opaque,
                                    const GURL& blob_url) {
  DCHECK(blob_url.SchemeIsBlob());
  const url::Origin target_origin = url::Origin::Create(blob_url);
  if (target_origin.scheme() == url::kFileScheme &&
      worker_origin.scheme() == url::kFileScheme) {
    return true;
  }
  return target_origin.opaque() &&
         (worker_origin.opaque() ||
          std::ranges::contains(url::GetLocalSchemes(),
                                worker_origin.scheme()) ||
          renderer_origin_is_opaque);
}

bool HasOpaqueCrossOriginIsolationKey(
    const AgentClusterKey& agent_cluster_key) {
  const std::optional<AgentClusterKey::CrossOriginIsolationKey>& coi_key =
      agent_cluster_key.GetCrossOriginIsolationKey();
  return coi_key.has_value() && coi_key->common_coi_origin.opaque();
}

bool IsRestrictedWorkerProcessLock(const ProcessLock& process_lock) {
  return process_lock.is_invalid() || process_lock.is_sandboxed() ||
         process_lock.is_pdf() || process_lock.is_error_page() ||
         (process_lock.AllowsAnySite() && process_lock.is_unused()) ||
         (process_lock.IsLockedToSite() && process_lock.HasOpaqueOrigin()) ||
         HasOpaqueCrossOriginIsolationKey(process_lock.agent_cluster_key());
}

}  // namespace

blink::StorageKey CalculateWorkerStorageKey(
    const GURL& script_url,
    const blink::StorageKey& creator_storage_key,
    bool is_opaque_origin_enabled) {
  if (script_url.SchemeIs(url::kDataScheme) && is_opaque_origin_enabled) {
    return DeriveOpaqueStorageKey(creator_storage_key);
  }
  return creator_storage_key;
}

url::Origin CalculateWorkerRendererOrigin(
    const GURL& script_url,
    const blink::StorageKey& worker_storage_key,
    bool is_opaque_origin_enabled,
    bool creator_renderer_origin_is_opaque) {
  if (!is_opaque_origin_enabled &&
      (script_url.SchemeIs(url::kDataScheme) ||
       (creator_renderer_origin_is_opaque && script_url.SchemeIsBlob() &&
        url::Origin::Create(script_url).opaque()))) {
    return url::Origin();
  }
  return worker_storage_key.origin();
}

bool DoesCreatorAllowFileUrlSupport(
    const url::Origin& creator_origin,
    base::FunctionRef<const blink::web_pref::WebPreferences*()>
        get_web_preferences,
    bool creator_worker_has_file_url_support) {
  if (creator_origin.scheme() != url::kFileScheme) {
    return false;
  }
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kAllowFileAccessFromFiles)) {
    return true;
  }
  if (const blink::web_pref::WebPreferences* web_preferences =
          get_web_preferences()) {
    return web_preferences->allow_file_access_from_workers &&
           (web_preferences->allow_file_access_from_file_urls ||
            web_preferences->allow_universal_access_from_file_urls);
  }
  return creator_worker_has_file_url_support;
}

bool DoesWebPreferencesAllowCrossOriginWorkerScript(
    const url::Origin& worker_origin,
    const blink::web_pref::WebPreferences& web_preferences) {
  if (!web_preferences.web_security_enabled) {
    return true;
  }
  return worker_origin.scheme() == url::kFileScheme &&
         web_preferences.allow_file_access_from_workers &&
         web_preferences.allow_universal_access_from_file_urls;
}

bool IsDedicatedWorkerScriptRequestAllowed(
    const url::Origin& creator_origin,
    bool creator_renderer_origin_is_opaque,
    const GURL& script_url,
    bool file_url_support,
    bool allows_cross_origin_by_web_prefs,
    BrowserContext* browser_context) {
  if (!creator_origin.opaque() && creator_origin.IsSameOriginWith(script_url)) {
    return true;
  }
  if (script_url.SchemeIs(url::kDataScheme) ||
      script_url.SchemeIs(url::kAboutScheme)) {
    return true;
  }
  if (script_url.SchemeIsBlob()) {
    if (IsCrossOriginBlobWorkerAllowed(
            creator_origin, creator_renderer_origin_is_opaque, script_url)) {
      return true;
    }
  } else if (creator_origin.opaque() &&
             DoesOpaqueWorkerOriginMatchPrecursor(creator_origin, script_url)) {
    return true;
  }
  if (file_url_support && creator_origin.scheme() == url::kFileScheme &&
      script_url.SchemeIsFile()) {
    return true;
  }
  if (allows_cross_origin_by_web_prefs ||
      base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableWebSecurity) ||
      IsOriginAllowedByCorsAccessList(creator_origin, script_url,
                                      browser_context)) {
    return true;
  }
  return !base::FeatureList::IsEnabled(
      features::kEnforceWorkerScriptSameOriginCheck);
}

bool IsServiceWorkerScriptRedirectAllowed(const url::Origin& worker_origin,
                                          const GURL& redirect_url,
                                          bool is_shared_worker) {
  if (!worker_origin.opaque() && worker_origin.IsSameOriginWith(redirect_url)) {
    return true;
  }
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableWebSecurity)) {
    return true;
  }
  if (is_shared_worker &&
      IsCrossOriginSharedWorkerAllowedByScheme(worker_origin, redirect_url)) {
    return true;
  }
  return !base::FeatureList::IsEnabled(
      features::kEnforceWorkerScriptSameOriginCheck);
}

bool IsCrossOriginWorkerResponseAllowed(
    const url::Origin& worker_origin,
    const GURL& initial_request_url,
    const GURL& final_response_url,
    const CrossOriginWorkerResponseOptions& options,
    BrowserContext* browser_context) {
  if (initial_request_url.SchemeIs(url::kDataScheme) &&
      final_response_url.SchemeIs(url::kDataScheme)) {
    return true;
  }
  if (initial_request_url.SchemeIs(url::kAboutScheme) &&
      final_response_url.SchemeIs(url::kAboutScheme) &&
      !options.was_fetched_via_service_worker) {
    return true;
  }
  if (initial_request_url.SchemeIsBlob() && final_response_url.SchemeIsBlob() &&
      !options.was_fetched_via_service_worker &&
      IsCrossOriginBlobWorkerAllowed(worker_origin,
                                     options.renderer_origin_is_opaque,
                                     final_response_url)) {
    return true;
  }
  if (worker_origin.opaque() && !options.was_fetched_via_service_worker &&
      !final_response_url.SchemeIsBlob() &&
      DoesOpaqueWorkerOriginMatchPrecursor(worker_origin, final_response_url)) {
    return true;
  }
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableWebSecurity)) {
    return true;
  }
  if (options.worker_type == WorkerScriptType::kSharedWorker &&
      IsCrossOriginSharedWorkerAllowedByScheme(worker_origin,
                                               final_response_url)) {
    return true;
  }
  if (!options.was_fetched_via_service_worker) {
    if (options.file_url_support &&
        worker_origin.scheme() == url::kFileScheme &&
        final_response_url.SchemeIsFile()) {
      return true;
    }
    if (options.allows_cross_origin_by_web_prefs ||
        IsOriginAllowedByCorsAccessList(worker_origin, final_response_url,
                                        browser_context)) {
      return true;
    }
  }
  return !base::FeatureList::IsEnabled(
      features::kEnforceWorkerScriptSameOriginCheck);
}

std::optional<url::Origin> GetNonOpaqueOrPrecursorOrigin(
    const url::Origin& origin) {
  if (!origin.opaque()) {
    if (origin.scheme() == url::kDataScheme) {
      return std::nullopt;
    }
    return origin;
  }
  const url::SchemeHostPort& precursor =
      origin.GetTupleOrPrecursorTupleIfOpaque();
  if (!precursor.IsValid() || precursor.scheme() == url::kDataScheme) {
    return std::nullopt;
  }
  return url::Origin::CreateFromNormalizedTuple(
      precursor.scheme(), precursor.host(), precursor.port());
}

bool CanWorkerProcessHostOrigin(RenderProcessHost* process_host,
                                const url::Origin& origin) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(process_host, base::NotFatalUntil::M160);
  auto* policy = ChildProcessSecurityPolicyImpl::GetInstance();
  const ChildProcessId process_id = process_host->GetID();
  const ProcessLock process_lock = policy->GetProcessLock(process_id);
  if (process_lock.is_invalid()) {
    return false;
  }
  const std::optional<url::Origin> non_opaque_origin =
      GetNonOpaqueOrPrecursorOrigin(origin);
  if (!non_opaque_origin.has_value()) {
    return true;
  }
  if (IsRestrictedWorkerProcessLock(process_lock)) {
    return false;
  }
  return policy->CanCommitNewOrigin(process_id, *non_opaque_origin);
}

bool CanCreatorProcessCreateSharedWorker(RenderProcessHost* creator_process,
                                         const SiteInfo& creator_site_info,
                                         const url::Origin& creator_origin) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK(creator_process);
  if (creator_site_info.IsSandboxed() || creator_site_info.is_pdf() ||
      creator_site_info.IsErrorPage() ||
      HasOpaqueCrossOriginIsolationKey(creator_site_info.agent_cluster_key())) {
    return false;
  }
  const std::optional<url::Origin> effective_creator_origin =
      GetNonOpaqueOrPrecursorOrigin(creator_origin);
  if (!effective_creator_origin.has_value()) {
    return false;
  }
  auto* policy = ChildProcessSecurityPolicyImpl::GetInstance();
  const ChildProcessId process_id = creator_process->GetID();
  const ProcessLock creator_process_lock = policy->GetProcessLock(process_id);
  if (IsRestrictedWorkerProcessLock(creator_process_lock)) {
    return false;
  }
  if (creator_origin.opaque() &&
      !policy->CanAccessDataForOrigin(process_id.value(),
                                      *effective_creator_origin)) {
    return false;
  }
  return policy->CanCommitNewOrigin(process_id, *effective_creator_origin);
}

}  // namespace content
