// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/preloading/prefetch/pre_prefetch_headers_cache.h"

#include <memory>
#include <optional>

#include "base/trace_event/trace_event.h"
#include "content/browser/preloading/prefetch/prefetch_params.h"
#include "content/browser/preloading/prefetch/prefetch_request.h"
#include "content/browser/preloading/prefetch/prefetch_resource_request_utils.h"
#include "content/browser/preloading/prefetch/prefetch_type.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/preload_pipeline_info.h"
#include "content/public/browser/preloading.h"
#include "content/public/browser/preloading_trigger_type.h"
#include "third_party/blink/public/mojom/loader/referrer.mojom.h"

namespace content {

network::HttpRequestHeadersUpdateParams
ComputePrePrefetchHeadersCacheEntryOnUIThread(
    BrowserContext* browser_context,
    const PrePrefetchHeadersCacheKey& key) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  TRACE_EVENT("loading", "ComputePrePrefetchHeadersCacheEntryOnUIThread");
  // Create a tentative `PrefetchRequest` to compute the
  // `PrePrefetchHeadersCache` entry based on `PrePrefetchHeadersCacheKey`.
  // TODO(crbug.com/470242977): Creating a full `PrefetchRequest` just to
  // calculate the header is redundant and ambiguous since some members do not
  // affect the header construction. Once we sort out the general
  // `PrefetchRequest` subset that is required for header construction, we can
  // create and pass it to the utility function instead.
  std::unique_ptr<const PrefetchRequest> tentative_prefetch_request =
      PrefetchRequest::CreateBrowserInitiatedWithoutWebContents(
          browser_context, key.origin.GetURL(),
          PrefetchType(PreloadingTriggerType::kEmbedder,
                       /*use_prefetch_proxy=*/false),
          /*histogram_suffix=*/"Tentative", blink::mojom::Referrer(),
          key.javascript_enabled,
          /*referring_origin=*/std::nullopt,
          /*no_vary_search_hint=*/std::nullopt,
          /*priority=*/std::nullopt,
          /*preload_pipeline_info=*/
          PreloadPipelineInfo::Create(
              /*planned_max_preloading_type=*/PreloadingType::kPrefetch),
          /*attempt=*/nullptr, /*additional_headers=*/{},
          /*request_status_listener=*/nullptr,
          /*ttl=*/PrefetchContainerDefaultTtlInPrefetchService(),
          /*should_append_variations_header=*/
          key.should_append_variations_header,
          /*should_disable_block_until_head_timeout=*/false);

  // We can safely assume `is_first_party_context_for_variations_header` to be
  // `true` here because currently PrePrefetches always have no initiator
  // origin. See `variations::IsFirstPartyContext()` for the details.
  // Note: if `should_append_variations_header` is `false`, variations header
  // will not be created anyway, so this value won't matter.
  // TODO(crbug.com/470242977): Revisit once we set `request_initiator`.
  const bool is_first_party_context_for_variations_header = true;

  return PrepareInitialHeadersForPrefetchPhase2(
      key.origin.GetURL(), *tentative_prefetch_request,
      is_first_party_context_for_variations_header);

  // If we will have additional UI thread dependent headers other than
  // prefetch standard ones above, that should also be considered here,
  // including the one that can come from embedders.
}

}  // namespace content
