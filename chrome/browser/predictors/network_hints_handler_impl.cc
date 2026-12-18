// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/predictors/network_hints_handler_impl.h"

#include <optional>

#include "base/feature_list.h"
#include "base/functional/function_ref.h"
#include "base/memory/ptr_util.h"
#include "chrome/browser/predictors/loading_predictor.h"
#include "chrome/browser/predictors/loading_predictor_factory.h"
#include "chrome/browser/predictors/predictors_features.h"
#include "chrome/browser/predictors/resource_prefetch_predictor.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/preconnect_manager.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/storage_partition.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "net/base/isolation_info.h"
#include "net/traffic_annotation/network_traffic_annotation.h"

namespace predictors {

namespace {

constexpr net::NetworkTrafficAnnotationTag kNetworkHintsTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("network_hints_preconnect",
                                        R"(
    semantics {
      sender: "Linkrel preconnector"
      description:
        "This request is issued near the start of a navigation to "
        "speculatively fetch resources that resulting page is predicted to "
        "request."
      trigger:
        "Navigating Chrome (by clicking on a link, bookmark, history item, "
        "using session restore, etc)."
      data:
        "Arbitrary site-controlled data can be included in the URL."
        "Requests may include cookies."
      destination: WEBSITE
      internal {
        contacts {
          owners: "//chrome/browser/predictors/OWNERS"
        }
      }
      user_data {
        type: SENSITIVE_URL
        type: WEB_CONTENT
      }
      last_reviewed: "2026-09-23"
    }
    policy {
      cookies_allowed: YES
      cookies_store: "user"
      setting:
        "Disable predictive operations under Settings > Performance "
        "> Preload pages for faster browsing and searching."
      chrome_policy {
        NetworkPredictionOptions {
          NetworkPredictionOptions: 2
        }
      }
    }
    comments:
      "This feature can be safely disabled, but enabling it may result in "
      "faster page loads."
)");

// Preconnects can be received from the renderer before commit messages, so
// need to use the key from the pending navigation, and not the committed
// navigation, unlike other consumers. This does mean on navigating away from a
// site, preconnect is more likely to incorrectly use the
// NetworkAnonymizationKey of the previous commit.
net::NetworkAnonymizationKey GetPendingNetworkAnonymizationKey(
    content::RenderFrameHost* render_frame_host) {
  return render_frame_host->GetPendingIsolationInfoForSubresources()
      .network_anonymization_key();
}

bool TryPreconnectWithLearnedCredentials(
    const url::SchemeHostPort& url,
    content::RenderFrameHost& render_frame_host,
    const content::StoragePartitionConfig& storage_partition_config,
    const net::IsolationInfo& isolation_info,
    LoadingPredictor* loading_predictor,
    base::FunctionRef<void(bool)> start_preconnect) {
  if (!storage_partition_config.is_default() ||
      !base::FeatureList::IsEnabled(
          features::kLoadingPredictorPreconnectCredentialsMode) ||
      !features::ShouldUseLocalPredictions() ||
      !render_frame_host.IsInPrimaryMainFrame() || !loading_predictor ||
      !loading_predictor->resource_prefetch_predictor()) {
    return false;
  }

  const std::optional<url::Origin>& top_origin =
      isolation_info.top_frame_origin();
  if (!top_origin || top_origin->opaque()) {
    return false;
  }

  PreconnectPrediction prediction;
  if (!loading_predictor->resource_prefetch_predictor()
           ->PredictPreconnectOrigins(top_origin->GetURL(), &prediction)) {
    return false;
  }

  const url::Origin target = url::Origin::Create(url.GetURL());
  bool matched = false;
  for (const auto& req : prediction.requests) {
    if (req.num_sockets > 0 && req.origin == target) {
      start_preconnect(req.allow_credentials);
      matched = true;
    }
  }
  return matched;
}

}  // namespace

NetworkHintsHandlerImpl::~NetworkHintsHandlerImpl() = default;

// static
void NetworkHintsHandlerImpl::Create(
    content::RenderFrameHost* frame_host,
    mojo::PendingReceiver<network_hints::mojom::NetworkHintsHandler> receiver) {
  mojo::MakeSelfOwnedReceiver(
      base::WrapUnique(new NetworkHintsHandlerImpl(frame_host)),
      std::move(receiver));
}

void NetworkHintsHandlerImpl::PrefetchDNS(
    const std::vector<url::SchemeHostPort>& urls) {
  if (!preconnect_manager_)
    return;

  content::RenderFrameHost* render_frame_host =
      content::RenderFrameHost::FromID(render_frame_host_id_);
  if (!render_frame_host)
    return;

  std::vector<GURL> gurls;
  for (const auto& url : urls) {
    gurls.emplace_back(url.GetURL());
  }
  base::UnguessableToken network_restrictions_id =
      render_frame_host->GetNetworkRestrictionsID();
  const content::StoragePartitionConfig& storage_partition_config =
      render_frame_host->GetStoragePartition()->GetConfig();
  preconnect_manager_->StartPreresolveHosts(
      gurls, GetPendingNetworkAnonymizationKey(render_frame_host),
      kNetworkHintsTrafficAnnotation, &storage_partition_config,
      network_restrictions_id);
}

void NetworkHintsHandlerImpl::Preconnect(const url::SchemeHostPort& url,
                                         bool allow_credentials) {
  if (!preconnect_manager_)
    return;

  if (url.scheme() != url::kHttpScheme && url.scheme() != url::kHttpsScheme) {
    return;
  }

  // TODO(mmenke):  Think about enabling cross-site preconnects, though that
  // will result in at least some cross-site information leakage.

  content::RenderFrameHost* render_frame_host =
      content::RenderFrameHost::FromID(render_frame_host_id_);
  if (!render_frame_host)
    return;

  base::UnguessableToken network_restrictions_id =
      render_frame_host->GetNetworkRestrictionsID();
  const content::StoragePartitionConfig& storage_partition_config =
      render_frame_host->GetStoragePartition()->GetConfig();
  const net::IsolationInfo isolation_info =
      render_frame_host->GetPendingIsolationInfoForSubresources();
  const net::NetworkAnonymizationKey& nak =
      isolation_info.network_anonymization_key();
  auto start_preconnect = [&](bool creds) {
    preconnect_manager_->StartPreconnectUrl(
        url.GetURL(), creds, nak, kNetworkHintsTrafficAnnotation,
        &storage_partition_config, network_restrictions_id,
        /*keepalive_config=*/std::nullopt, mojo::NullRemote());
  };

  if (allow_credentials &&
      TryPreconnectWithLearnedCredentials(
          url, *render_frame_host, storage_partition_config, isolation_info,
          loading_predictor_.get(), start_preconnect)) {
    return;
  }

  start_preconnect(allow_credentials);
}

NetworkHintsHandlerImpl::NetworkHintsHandlerImpl(
    content::RenderFrameHost* frame_host)
    : render_frame_host_id_(frame_host->GetGlobalId()) {
  // Get the PreconnectManager for this process.
  auto* render_process_host = frame_host->GetProcess();
  auto* profile =
      Profile::FromBrowserContext(render_process_host->GetBrowserContext());
  auto* loading_predictor =
      predictors::LoadingPredictorFactory::GetForProfile(profile);
  if (loading_predictor) {
    loading_predictor_ = loading_predictor->GetWeakPtr();
    if (loading_predictor->preconnect_manager()) {
      preconnect_manager_ =
          loading_predictor->preconnect_manager()->GetWeakPtr();
    }
  }
}

}  // namespace predictors
