// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#ifndef CONTENT_BROWSER_WORKER_HOST_WORKER_UTIL_H_
#define CONTENT_BROWSER_WORKER_HOST_WORKER_UTIL_H_

#include <optional>

#include "base/feature_list.h"
#include "base/functional/function_ref.h"
#include "content/common/content_export.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace blink::web_pref {
struct WebPreferences;
}  // namespace blink::web_pref

namespace content {

class BrowserContext;
class RenderProcessHost;
class SiteInfo;

// Preserves the creator's origin and BrowsingInstance process-isolation state
// when allocating non-cross-origin-isolated SharedWorker SiteInstances, and
// verifies creator and worker process eligibility before allocating a worker
// SiteInstance or locking subresource factories to the creator's origin.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kSharedWorkerSiteInstanceFromCreatorOrigin);
// Returns the StorageKey that should be used for a worker (dedicated or shared)
// with the given `script_url`.
//
// Workers created from data: URLs are required by the HTML spec (10.2.6.2
// Script settings for workers, Step 3) to have a unique opaque origin. When
// the kDataUrlWorkerOpaqueOrigin feature is enabled, this function returns an
// opaque StorageKey derived from the
// `creator_storage_key`.
//
// This opaque origin is important for correctly partitioning storage and other
// APIs. For more context on storage partitioning, see:
// - https://privacysandbox.google.com/cookies/storage-partitioning/
// -
// https://github.com/wanderview/quota-storage-partitioning/blob/main/explainer.md
CONTENT_EXPORT blink::StorageKey CalculateWorkerStorageKey(
    const GURL& script_url,
    const blink::StorageKey& creator_storage_key,
    bool is_opaque_origin_enabled);

// Returns a new StorageKey with a unique opaque origin derived from
// `storage_key`, preserving its precursor origin, top-level site, and nonce (if
// any), and marking the ancestor chain bit as cross-site.
CONTENT_EXPORT blink::StorageKey DeriveOpaqueStorageKey(
    const blink::StorageKey& storage_key);

// Returns the origin that should be used by the worker on the renderer side.
// This will almost always be the same as the origin of `worker_storage_key`,
// except in the case of data: URL workers (or nested blob:null/ workers
// created by them) when the kDataUrlWorkerOpaqueOrigin feature is disabled.
// TODO(crbug.com/40051700): Remove this when the feature is enabled by default.
CONTENT_EXPORT url::Origin CalculateWorkerRendererOrigin(
    const GURL& script_url,
    const blink::StorageKey& worker_storage_key,
    bool is_opaque_origin_enabled,
    bool creator_renderer_origin_is_opaque = false);

// Returns whether the worker should be allowed to load file URLs.
// This is allowed only when `creator_origin` is a file URL and at least one of
// the following conditions is met:
// - The --allow-file-access-from-files command-line switch is present.
// - `get_web_preferences` returns WebPreferences that allow file access from
//   file URLs or universal access from file URLs.
// - `get_web_preferences` returns nullptr and
//   `creator_worker_has_file_url_support` is true.
// `get_web_preferences` is invoked lazily only when needed.
CONTENT_EXPORT bool DoesCreatorAllowFileUrlSupport(
    const url::Origin& creator_origin,
    base::FunctionRef<const blink::web_pref::WebPreferences*()>
        get_web_preferences,
    bool creator_worker_has_file_url_support = false);

// Returns whether `web_preferences` grants cross-origin worker script access
// for `worker_origin` (either because web security is disabled or because
// `worker_origin` is a `file:` origin with universal access enabled).
CONTENT_EXPORT bool DoesWebPreferencesAllowCrossOriginWorkerScript(
    const url::Origin& worker_origin,
    const blink::web_pref::WebPreferences& web_preferences);

// Returns whether a dedicated worker created by `creator_origin` is permitted
// to start loading `script_url`. `browser_context` may be nullptr when
// unavailable.
CONTENT_EXPORT bool IsDedicatedWorkerScriptRequestAllowed(
    const url::Origin& creator_origin,
    bool creator_renderer_origin_is_opaque,
    const GURL& script_url,
    bool file_url_support,
    bool allows_cross_origin_by_web_prefs,
    BrowserContext* browser_context);

// Returns whether a worker with `worker_origin` is permitted to follow a
// Service-Worker-produced main script redirect to `redirect_url`.
CONTENT_EXPORT bool IsServiceWorkerScriptRedirectAllowed(
    const url::Origin& worker_origin,
    const GURL& redirect_url,
    bool is_shared_worker);

// Identifies the type of worker for cross-origin script response validation.
enum class WorkerScriptType {
  kDedicatedWorker,
  kSharedWorker,
};

// Options controlling cross-origin worker response validation in
// `IsCrossOriginWorkerResponseAllowed()`.
struct CONTENT_EXPORT CrossOriginWorkerResponseOptions {
  WorkerScriptType worker_type = WorkerScriptType::kDedicatedWorker;
  bool renderer_origin_is_opaque = false;
  bool was_fetched_via_service_worker = false;
  bool file_url_support = false;
  bool allows_cross_origin_by_web_prefs = false;
};

// Returns whether a worker with `worker_origin` and `initial_request_url` is
// permitted to adopt a `final_response_url` that is not same-origin with
// `worker_origin` (such as `data:` URL workers, local-scheme `blob:` URL
// workers, precursor-matching opaque-origin workers, or contexts with explicit
// cross-origin access overrides). Network-only overrides (`file_url_support`,
// `allows_cross_origin_by_web_prefs`, `SharedCorsOriginAccessList`, and `blob:`
// / opaque precursor exceptions) are ignored when
// `was_fetched_via_service_worker` is true. `browser_context` may be nullptr
// when unavailable.
CONTENT_EXPORT bool IsCrossOriginWorkerResponseAllowed(
    const url::Origin& worker_origin,
    const GURL& initial_request_url,
    const GURL& final_response_url,
    const CrossOriginWorkerResponseOptions& options,
    BrowserContext* browser_context);

// Returns `origin` if non-opaque (excluding non-standard data: origins), an
// origin constructed from `origin`'s precursor tuple if `origin` is opaque with
// a valid precursor, or `std::nullopt` if `origin` has no non-data tuple.
CONTENT_EXPORT std::optional<url::Origin> GetNonOpaqueOrPrecursorOrigin(
    const url::Origin& origin);

// Returns true if non-null `process_host` has a valid ProcessLock and either
// `origin` has no non-data origin or precursor (i.e.,
// `GetNonOpaqueOrPrecursorOrigin` returns `std::nullopt`) or `process_host` is
// permitted by ChildProcessSecurityPolicy (excluding sandboxed, PDF,
// error-page, opaque-locked, opaque cross-origin-isolation key, and unused
// allows-any-site locks) to commit `origin` (or its precursor when `origin` is
// opaque). Must be called on the UI thread.
CONTENT_EXPORT bool CanWorkerProcessHostOrigin(RenderProcessHost* process_host,
                                               const url::Origin& origin);

// Returns true if non-null `creator_process` (with its `creator_site_info`)
// is eligible to create or connect to a SharedWorker for `creator_origin`.
// Rejects precursorless opaque origins and synthetic `data:` origins, invalid,
// sandboxed, PDF, error-page, opaque-locked (e.g. data: or blob:null/), unused
// allows-any-site, and opaque cross-origin-isolation key locks—as well as
// sandboxed, PDF, error-page, or opaque cross-origin-isolation key
// `creator_site_info` states—and verifies that `creator_process` is authorized
// for the non-opaque creator origin or opaque precursor (requiring a committed
// non-opaque precursor origin when `creator_origin` is opaque). Must be called
// on the UI thread.
CONTENT_EXPORT bool CanCreatorProcessCreateSharedWorker(
    RenderProcessHost* creator_process,
    const SiteInfo& creator_site_info,
    const url::Origin& creator_origin);

}  // namespace content

#endif  // CONTENT_BROWSER_WORKER_HOST_WORKER_UTIL_H_
