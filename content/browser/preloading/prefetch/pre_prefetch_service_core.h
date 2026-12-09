// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_PRELOADING_PREFETCH_PRE_PREFETCH_SERVICE_CORE_H_
#define CONTENT_BROWSER_PRELOADING_PREFETCH_PRE_PREFETCH_SERVICE_CORE_H_

#include <memory>
#include <optional>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/types/pass_key.h"
#include "content/browser/preloading/prefetch/pre_prefetch_headers_cache.h"
#include "content/public/browser/prefetch_headers_update_params.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/network/public/cpp/http_request_headers_update_params.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"

namespace content {

class BrowserContext;
class PrefetchRequest;
class PrePrefetchHandle;
class PrePrefetchServiceImpl;

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(PrePrefetchStartResult)
enum class PrePrefetchStartResult {
  // PrePrefetch has been successfully started.
  kStarted = 0,
  // PrePrefetch failed because the `URLLoaderFactory` was disconnected.
  kFailedURLLoaderFactoryDisconnected = 1,
  // PrePrefetch failed because the requested origin did not match the
  // `PrePrefetchHeadersCache`.
  kFailedPrePrefetchHeadersCacheMissed = 2,
  kMaxValue = kFailedPrePrefetchHeadersCacheMissed,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:PrePrefetchStartResult)

// The internal class owned by `PrePrefetchServiceImpl` to run the substantial
// tasks of it on `core_task_runner_` (`SequencedTaskRunner`) ensuring
// sequential accesses. Please see `PrePrefetchServiceImpl` class comment for
// more details.
class PrePrefetchServiceCore {
 public:
  PrePrefetchServiceCore(
      base::WeakPtr<BrowserContext> browser_context,
      mojo::PendingRemote<network::mojom::URLLoaderFactory> pending_factory,
      PrePrefetchHeadersCache pre_prefetch_headers_cache,
      std::vector<PrePrefetchUpdateHeadersCallback>
          non_ui_thread_update_headers_callbacks);
  ~PrePrefetchServiceCore();

  void StartPrePrefetchRequest(
      base::PassKey<PrePrefetchServiceImpl> pass_key,
      std::unique_ptr<const PrefetchRequest> prefetch_request,
      std::unique_ptr<PrePrefetchHandle>* out_handle,
      base::ScopedClosureRunner on_done_runner);

  // Prohibits `URLLoaderFactory` refresh for testing.
  static void SetShouldProhibitURLLoaderFactoryRefreshForTesting(
      bool should_prohibit);

 private:
  SEQUENCE_CHECKER(sequence_checker_);

  void PostGetNewURLLoaderFactoryToUIThread();

  void UpdateURLLoaderFactory(
      mojo::PendingRemote<network::mojom::URLLoaderFactory> factory);

  void PostComputePrePrefetchHeadersCacheEntryToUIThread(
      const PrePrefetchHeadersCacheKey& key);

  void OnPrePrefetchHeadersCacheEntryComputed(
      PrePrefetchHeadersCacheKey key,
      std::optional<network::HttpRequestHeadersUpdateParams>
          pre_prefetch_headers_cache_entry);

  base::WeakPtr<BrowserContext> browser_context_weak_on_ui_thread_;
  mojo::Remote<network::mojom::URLLoaderFactory> factory_;

  // Cached UI-thread-dependent PrePrefetch request headers per
  // `PrePrefetchHeadersCacheKey`, utilized for saving a thread hop to the UI
  // thread if an upcoming PrePrefetch hits this cache.
  // TODO(crbug.com/452389538): Consider how to refresh these.
  PrePrefetchHeadersCache pre_prefetch_headers_cache_;

  // Tracks in-flight `PrePrefetchHeadersCache` entry computation requests to
  // avoid posting duplicate UI tasks for the exact same key parameters.
  base::flat_set<PrePrefetchHeadersCacheKey>
      pending_pre_prefetch_headers_cache_keys_;

  // Callbacks that can be called on `PrePrefetchContainer::Start()`
  // (`PrePrefetchServiceCore` sequence) to modify the PrePrefetch initial
  // request headers. Therefore, for example, this can conceptually emulate
  // header modifications performed in
  // `ContentBrowserClient::WillCreateURLLoaderFactory`.
  std::vector<PrePrefetchUpdateHeadersCallback>
      non_ui_thread_update_headers_callbacks_;

  base::WeakPtrFactory<PrePrefetchServiceCore> weak_ptr_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_PRELOADING_PREFETCH_PRE_PREFETCH_SERVICE_CORE_H_
