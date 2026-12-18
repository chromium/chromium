// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/navigation_predictor/anchor_element_preloader.h"

#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/metrics/histogram_functions.h"
#include "chrome/browser/navigation_predictor/navigation_predictor_features.h"
#include "chrome/browser/predictors/loading_predictor.h"
#include "chrome/browser/predictors/loading_predictor_factory.h"
#include "chrome/browser/preloading/chrome_preloading.h"
#include "chrome/browser/preloading/preloading_prefs.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/preloading.h"
#include "content/public/browser/preloading_data.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/browser/web_contents.h"
#include "net/base/isolation_info.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/schemeful_site.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/page_transition_types.h"
#include "url/scheme_host_port.h"

namespace {
bool is_match_for_preconnect(const url::SchemeHostPort& preconnected_origin,
                             const GURL& visited_url) {
  return preconnected_origin == url::SchemeHostPort(visited_url);
}
}  // anonymous namespace

content::PreloadingFailureReason ToFailureReason(
    AnchorPreloadingFailureReason reason) {
  return static_cast<content::PreloadingFailureReason>(reason);
}

AnchorElementPreloader::~AnchorElementPreloader() = default;

AnchorElementPreloader::AnchorElementPreloader(
    content::RenderFrameHost& render_frame_host)
    : render_frame_host_(render_frame_host) {
  content::PreloadingData* preloading_data =
      content::PreloadingData::GetOrCreateForWebContents(
          content::WebContents::FromRenderFrameHost(&*render_frame_host_));
  preloading_data->SetIsNavigationInDomainCallback(
      chrome_preloading_predictor::kPointerDownOnAnchor,
      base::BindRepeating([](content::NavigationHandle* navigation_handle)
                              -> bool {
        auto page_transition = navigation_handle->GetPageTransition();
        return ui::PageTransitionCoreTypeIs(
                   page_transition, ui::PageTransition::PAGE_TRANSITION_LINK) &&
               (page_transition & ui::PAGE_TRANSITION_CLIENT_REDIRECT) == 0 &&
               ui::PageTransitionIsNewNavigation(page_transition);
      }));
}

void AnchorElementPreloader::MaybePreconnect(const GURL& target) {
  auto* web_contents =
      content::WebContents::FromRenderFrameHost(&*render_frame_host_);
  content::PreloadingData* preloading_data =
      content::PreloadingData::GetOrCreateForWebContents(web_contents);
  url::SchemeHostPort scheme_host_port(target);
  content::PreloadingURLMatchCallback match_callback =
      base::BindRepeating(is_match_for_preconnect, scheme_host_port);

  // For now we add a prediction with a confidence of 100. In the future we will
  // likely compute the confidence by looking at different factors (e.g. anchor
  // element dimensions, last time since scroll, etc.).
  ukm::SourceId triggered_primary_page_source_id =
      web_contents->GetPrimaryMainFrame()->GetPageUkmSourceId();
  preloading_data->AddPreloadingPrediction(
      chrome_preloading_predictor::kPointerDownOnAnchor,
      /*confidence=*/100, match_callback, triggered_primary_page_source_id);
  content::PreloadingAttempt* attempt = preloading_data->AddPreloadingAttempt(
      chrome_preloading_predictor::kPointerDownOnAnchor,
      content::PreloadingType::kPreconnect, match_callback,
      triggered_primary_page_source_id);

  if (content::PreloadingEligibility eligibility =
          prefetch::IsSomePreloadingEnabled(
              *Profile::FromBrowserContext(
                   render_frame_host_->GetBrowserContext())
                   ->GetPrefs());
      eligibility != content::PreloadingEligibility::kEligible) {
    attempt->SetEligibility(eligibility);
    return;
  }

  auto* loading_predictor = predictors::LoadingPredictorFactory::GetForProfile(
      Profile::FromBrowserContext(render_frame_host_->GetBrowserContext()));
  if (!loading_predictor) {
    attempt->SetEligibility(ToPreloadingEligibility(
        ChromePreloadingEligibility::kUnableToGetLoadingPredictor));
    return;
  }

  attempt->SetEligibility(content::PreloadingEligibility::kEligible);

  // There is no feature-specific holdback, but the attempt could be held back
  // due to other holdbacks.
  if (attempt->ShouldHoldback()) {
    return;
  }

  if (preconnected_targets_.find(scheme_host_port) !=
      preconnected_targets_.end()) {
    // We've already preconnected to that origin.
    attempt->SetTriggeringOutcome(
        content::PreloadingTriggeringOutcome::kDuplicate);
    return;
  }

  preconnected_targets_.insert(scheme_host_port);
  attempt->SetTriggeringOutcome(
      content::PreloadingTriggeringOutcome::kTriggeredButOutcomeUnknown);

  // Top-level navigations connect under the target site's same-site NAK,
  // whereas subframes, embedded guests, and non-default storage partitions must
  // stay scoped to the initiating frame's NAK (crbug.com/496093673).
  net::NetworkAnonymizationKey network_anonymization_key =
      (base::FeatureList::IsEnabled(
           features::kAnchorElementPreconnectTargetNak) &&
       render_frame_host_->IsInPrimaryMainFrame() &&
       !render_frame_host_->GetParentOrOuterDocumentOrEmbedder() &&
       render_frame_host_->GetStoragePartition()->GetConfig().is_default())
          ? net::NetworkAnonymizationKey::CreateSameSite(
                net::SchemefulSite(target))
          : render_frame_host_->GetIsolationInfoForSubresources()
                .network_anonymization_key();
  loading_predictor->PreconnectURLIfAllowed(
      target, /*allow_credentials=*/true, network_anonymization_key,
      render_frame_host_->GetNetworkRestrictionsID());
}
