// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/blocked_content/ad_script_navigation_throttle.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/metrics/histogram_functions.h"
#include "components/page_load_metrics/browser/metrics_web_contents_observer.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "extensions/buildflags/buildflags.h"
#include "net/base/schemeful_site.h"
#include "services/network/public/mojom/source_location.mojom.h"
#include "third_party/blink/public/mojom/devtools/inspector_issue.mojom.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "extensions/common/constants.h"
#endif

BASE_FEATURE(kBlockAdScriptMainFrameNavigationsWithoutUserGesture,
             base::FEATURE_DISABLED_BY_DEFAULT);

namespace {

// Identifies the W3C intervention reports sent by this throttle.
constexpr char kInterventionReportId[] = "GesturelessAdNavigationIntervention";

constexpr char kBlockedReportMessage[] =
    "A main-frame navigation initiated by an ad script without user "
    "activation was blocked.";

// Returns true if the navigation is renderer-initiated by an ad script
// without user activation and targets a URL cross-site from the page.
bool IsAdNavigationWithoutUserGesture(
    content::NavigationHandle& navigation_handle) {
  CHECK(navigation_handle.IsInPrimaryMainFrame());
  CHECK(!navigation_handle.HasCommitted());

  if (!navigation_handle.IsRendererInitiated() ||
      !navigation_handle.StartedByAd() ||
      navigation_handle.StartedWithTransientActivation()) {
    return false;
  }

  // `GetOriginToCommit()` returns `std::nullopt` if the response will not
  // commit a document (e.g., downloads or HTTP 204/205 responses).
  std::optional<url::Origin> origin_to_commit =
      navigation_handle.GetOriginToCommit();
  if (!origin_to_commit.has_value()) {
    return false;
  }

  // If this tab is still on its initial empty document (e.g., opened via
  // `w = window.open("")` with a user gesture — which is gated by the popup
  // blocker and consumes the user gesture — and then navigated via
  // `w.location = ...`), allow the navigation to proceed.
  if (navigation_handle.IsNavigatingFromInitialEmptyDocument()) {
    return false;
  }

  content::WebContents* contents = navigation_handle.GetWebContents();
  // Same-site navigations with the last committed origin are exempt.
  if (net::SchemefulSite::IsSameSite(
          contents->GetPrimaryMainFrame()->GetLastCommittedOrigin(),
          *origin_to_commit)) {
    return false;
  }

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // Exempt navigating to or from extension URLs.
  if (navigation_handle.GetURL().SchemeIs(extensions::kExtensionScheme) ||
      contents->GetLastCommittedURL().SchemeIs(extensions::kExtensionScheme)) {
    return false;
  }
#endif

  return true;
}

}  // namespace

void AdScriptNavigationThrottle::MaybeCreateAndAdd(
    content::NavigationThrottleRegistry& registry) {
  if (registry.GetNavigationHandle().IsInPrimaryMainFrame()) {
    registry.AddThrottle(
        std::make_unique<AdScriptNavigationThrottle>(registry));
  }
}

AdScriptNavigationThrottle::AdScriptNavigationThrottle(
    content::NavigationThrottleRegistry& registry)
    : content::NavigationThrottle(registry) {
  started_in_foreground_ =
      navigation_handle()->GetWebContents()->GetVisibility() ==
      content::Visibility::VISIBLE;
}

AdScriptNavigationThrottle::~AdScriptNavigationThrottle() = default;

content::NavigationThrottle::ThrottleCheckResult
AdScriptNavigationThrottle::WillProcessResponse() {
  if (!IsAdNavigationWithoutUserGesture(*navigation_handle())) {
    return content::NavigationThrottle::PROCEED;
  }

  content::RenderFrameHost* main_rfh =
      navigation_handle()->GetWebContents()->GetPrimaryMainFrame();
  page_load_metrics::MetricsWebContentsObserver::RecordFeatureUsage(
      main_rfh,
      blink::mojom::WebFeature::kAdScriptMainFrameNavigationWithoutUserGesture);
  base::UmaHistogramBoolean(
      "Navigation.AdScriptMainFrameNavigation.WithoutUserGesture."
      "StartVisibility",
      started_in_foreground_);

  if (!base::FeatureList::IsEnabled(
          kBlockAdScriptMainFrameNavigationsWithoutUserGesture)) {
    return content::NavigationThrottle::PROCEED;
  }

  content::RenderFrameHost* initiator_rfh = nullptr;
  if (const auto& initiator_token =
          navigation_handle()->GetInitiatorFrameToken()) {
    initiator_rfh = content::RenderFrameHost::FromFrameToken(
        content::GlobalRenderFrameHostToken(
            navigation_handle()->GetInitiatorProcessId(), *initiator_token));
  }

  // Surface the intervention in the DevTools Issues panel. Route to the
  // initiating frame when it is active and in the same page so OOPIF
  // `sourceCodeLocation` links resolve against the initiator's DevTools target.
  content::RenderFrameHost* issue_rfh =
      (initiator_rfh && initiator_rfh->IsActive() &&
       initiator_rfh->GetOutermostMainFrame() == main_rfh)
          ? initiator_rfh
          : main_rfh;
  auto generic_details = blink::mojom::GenericIssueDetails::New();
  generic_details->error_type = blink::mojom::GenericIssueErrorType::
      kAdScriptMainFrameNavigationWithoutUserGesture;
  generic_details->frame_id = issue_rfh->GetDevToolsFrameToken().ToString();
  const auto& source_location = navigation_handle()->GetSourceLocation();
  if (!source_location.url.empty()) {
    auto affected_location = blink::mojom::AffectedLocation::New();
    affected_location->url = source_location.url;
    // `network::mojom::SourceLocation` uses 1-based line and column numbers
    // (0 = unknown), whereas `blink::mojom::AffectedLocation` is 0-based.
    affected_location->line =
        source_location.line > 0 ? source_location.line - 1 : 0;
    affected_location->column =
        source_location.column > 0 ? source_location.column - 1 : 0;
    generic_details->source_code_location = std::move(affected_location);
  }
  auto details = blink::mojom::InspectorIssueDetails::New();
  details->generic_issue_details = std::move(generic_details);
  issue_rfh->ReportInspectorIssue(blink::mojom::InspectorIssueInfo::New(
      blink::mojom::InspectorIssueCode::kGenericIssue, std::move(details)));

  // Send a W3C Intervention Report to the initiating frame (if still active
  // and same-origin with the initiator), and also to the primary main frame if
  // it differs from the initiator so the embedding page is notified of blocked
  // top-level navigation attempts.
  if (initiator_rfh && initiator_rfh->IsActive() &&
      navigation_handle()->GetInitiatorOrigin().has_value() &&
      initiator_rfh->GetLastCommittedOrigin().IsSameOriginWith(
          *navigation_handle()->GetInitiatorOrigin())) {
    initiator_rfh->SendInterventionReport(kInterventionReportId,
                                          kBlockedReportMessage,
                                          /*child_frame=*/nullptr);
  }
  if (main_rfh != initiator_rfh) {
    content::RenderFrameHost* child_frame = nullptr;
    if (initiator_rfh && initiator_rfh->IsActive()) {
      for (content::RenderFrameHost* rfh = initiator_rfh; rfh;
           rfh = rfh->GetParent()) {
        if (rfh->GetParent() == main_rfh) {
          child_frame = rfh;
          break;
        }
      }
    }
    main_rfh->SendInterventionReport(kInterventionReportId,
                                     kBlockedReportMessage, child_frame);
  }

  return content::NavigationThrottle::CANCEL_AND_IGNORE;
}

const char* AdScriptNavigationThrottle::GetNameForLogging() {
  return "AdScriptNavigationThrottle";
}
