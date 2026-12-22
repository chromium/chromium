// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/predictors/lcp_critical_path_predictor/lcp_critical_path_predictor_host.h"

#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/memory/self_deleting.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "content/public/browser/render_frame_host.h"
#include "mojo/public/cpp/bindings/unverified.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/loader/lcp_critical_path_predictor_util.h"
#include "url/gurl.h"

namespace {

size_t GetLCPPFontURLPredictorMaxUrlLength() {
  return blink::features::kLCPPFontURLPredictorMaxUrlLength.Get();
}

}  // namespace

namespace predictors {

LCPCriticalPathPredictorHost::LCPCriticalPathPredictorHost(
    content::RenderFrameHost& render_frame_host,
    mojo::PendingReceiver<blink::mojom::LCPCriticalPathPredictorHost> receiver,
    base::SelfDeletingPassKey key)
    : content::DocumentService<blink::mojom::LCPCriticalPathPredictorHost>(
          render_frame_host,
          std::move(receiver),
          key) {}

void LCPCriticalPathPredictorHost::Create(
    content::RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<blink::mojom::LCPCriticalPathPredictorHost>
        receiver) {
  // Only valid for the main frame.
  if (render_frame_host->GetParentOrOuterDocument()) {
    return;
  }

  // The object is bound to the lifetime of the |render_frame_host| and the mojo
  // connection. See DocumentService for details.
  base::MakeSelfDeleting<LCPCriticalPathPredictorHost>(*render_frame_host,
                                                       std::move(receiver));
}

LCPCriticalPathPredictorHost::~LCPCriticalPathPredictorHost() = default;

LcpCriticalPathPredictorPageLoadMetricsObserver* LCPCriticalPathPredictorHost::
    GetLcpCriticalPathPredictorPageLoadMetricsObserver() const {
  // Due to an unresolved bug (crbug.com/40847334), GetForPage can return
  // nullptr.
  if (auto* page_data =
          LcpCriticalPathPredictorPageLoadMetricsObserver::PageData::GetForPage(
              render_frame_host().GetPage())) {
    // `LcpCriticalPathPredictorPageLoadMetricsObserver::OnCommit()` stores
    // `LcpCriticalPathPredictorPageLoadMetricsObserver` in `PageData` as a weak
    // pointer. This weak pointer can be deleted at any time.
    return page_data->GetLcpCriticalPathPredictorPageLoadMetricsObserver();
  }
  return nullptr;
}

void LCPCriticalPathPredictorHost::OnLcpUpdated(
    mojo::Unverified<blink::mojom::LcpElementPtr> unverified_lcp_element) {
  base::expected<blink::mojom::LcpElementPtr, std::string> lcp_element =
      std::move(unverified_lcp_element)
          .Extract([](const blink::mojom::LcpElementPtr& element)
                       -> base::expected<void, std::string> {
            if (element->locator &&
                element->locator->size() >
                    blink::features::
                        kLCPCriticalPathPredictorMaxElementLocatorLength
                            .Get()) {
              return base::unexpected(
                  std::string("element_locator_string must be less than ") +
                  blink::features::
                      kLCPCriticalPathPredictorMaxElementLocatorLength.name);
            }
            return base::ok();
          });
  if (!lcp_element.has_value()) {
    ReportBadMessageAndDeleteThis(lcp_element.error());
    return;
  }
  if (auto* plmo = GetLcpCriticalPathPredictorPageLoadMetricsObserver()) {
    plmo->OnLcpUpdated(std::move(lcp_element).value());
  }
}

void LCPCriticalPathPredictorHost::OnLcpTimingPredictedForTesting(
    const std::optional<std::string>& element_locator) {
  if (auto* plmo = GetLcpCriticalPathPredictorPageLoadMetricsObserver()) {
    plmo->OnLcpTimingPredictedForTesting(element_locator);
  }
}

void LCPCriticalPathPredictorHost::SetLcpInfluencerScriptUrls(
    const std::vector<GURL>& lcp_influencer_scripts) {
  if (!blink::LcppScriptObserverEnabled()) {
    return;
  }
  if (auto* plmo = GetLcpCriticalPathPredictorPageLoadMetricsObserver()) {
    plmo->SetLcpInfluencerScriptUrls(lcp_influencer_scripts);
  }
}

void LCPCriticalPathPredictorHost::AddPreconnectOrigin(
    const url::Origin& origin) {
  if (!base::FeatureList::IsEnabled(
          blink::features::kLCPPAutoPreconnectLcpOrigin)) {
    return;
  }
  if (auto* plmo = GetLcpCriticalPathPredictorPageLoadMetricsObserver()) {
    plmo->AddPreconnectOrigin(origin);
  }
}

void LCPCriticalPathPredictorHost::SetUnusedPreloads(
    const std::vector<GURL>& unused_preloads) {
  if (!base::FeatureList::IsEnabled(blink::features::kLCPPDeferUnusedPreload)) {
    return;
  }
  if (auto* plmo = GetLcpCriticalPathPredictorPageLoadMetricsObserver()) {
    plmo->SetUnusedPreloads(unused_preloads);
  }
}

void LCPCriticalPathPredictorHost::NotifyFetchedFont(
    mojo::Unverified<GURL> unverified_font_url,
    bool hit) {
  if (!base::FeatureList::IsEnabled(blink::features::kLCPPFontURLPredictor)) {
    ReportBadMessageAndDeleteThis(
        "NotifyFetchedFont can be called only if kLCPPFontURLPredictor is "
        "enabled.");
    return;
  }
  base::expected<GURL, std::string> font_url =
      std::move(unverified_font_url)
          .Extract([](const GURL& url) -> base::expected<void, std::string> {
            if (!url.SchemeIsHTTPOrHTTPS()) {
              return base::unexpected(
                  "url format must be checked in the caller.");
            }
            return base::ok();
          });
  if (!font_url.has_value()) {
    ReportBadMessageAndDeleteThis(font_url.error());
    return;
  }
  if (font_url.value().spec().length() >
      GetLCPPFontURLPredictorMaxUrlLength()) {
    // The size can be different between KURL and GURL, not reporting
    // bad message.
    return;
  }
  if (auto* plmo = GetLcpCriticalPathPredictorPageLoadMetricsObserver()) {
    plmo->AppendFetchedFontUrl(font_url.value(), hit);
  }
}

void LCPCriticalPathPredictorHost::NotifyFetchedSubresource(
    mojo::Unverified<GURL> unverified_subresource_url,
    mojo::Unverified<base::TimeDelta> unverified_subresource_load_start,
    network::mojom::RequestDestination request_destination) {
  if (!base::FeatureList::IsEnabled(
          blink::features::kHttpDiskCachePrewarming) &&
      !base::FeatureList::IsEnabled(
          blink::features::kLCPPPrefetchSubresource)) {
    ReportBadMessageAndDeleteThis(
        "NotifyFetchedSubresource can be called "
        "only if kHttpDiskCachePrewarming or kLCPPPrefetchSubresource are "
        "enabled.");
    return;
  }
  base::expected<GURL, std::string> subresource_url =
      std::move(unverified_subresource_url)
          .Extract([](const GURL& url) -> base::expected<void, std::string> {
            if (!url.SchemeIsHTTPOrHTTPS()) {
              return base::unexpected("url scheme must be HTTP or HTTPS.");
            }
            return base::ok();
          });
  if (!subresource_url.has_value()) {
    ReportBadMessageAndDeleteThis(subresource_url.error());
    return;
  }
  base::expected<base::TimeDelta, std::string> subresource_load_start =
      std::move(unverified_subresource_load_start)
          .Extract([](const base::TimeDelta& load_start)
                       -> base::expected<void, std::string> {
            if (load_start.is_negative()) {
              return base::unexpected(
                  "subresource load start must not be negative value.");
            }
            return base::ok();
          });
  if (!subresource_load_start.has_value()) {
    ReportBadMessageAndDeleteThis(subresource_load_start.error());
    return;
  }
  if (subresource_url.value().spec().length() >
      blink::features::kHttpDiskCachePrewarmingMaxUrlLength.Get()) {
    // The size can be different between KURL and GURL, not reporting
    // bad message.
    return;
  }
  if (auto* plmo = GetLcpCriticalPathPredictorPageLoadMetricsObserver()) {
    plmo->AppendFetchedSubresourceUrl(subresource_url.value(),
                                      subresource_load_start.value(),
                                      request_destination);
  }
}

}  // namespace predictors
