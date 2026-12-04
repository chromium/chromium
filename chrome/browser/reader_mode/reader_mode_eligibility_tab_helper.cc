// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/reader_mode/reader_mode_eligibility_tab_helper.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/values.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "components/optimization_guide/core/hints/optimization_guide_decider.h"
#include "components/optimization_guide/proto/hints.pb.h"
#include "components/web_distiller/content/browser/distillability_driver.h"
#include "components/web_distiller/content/browser/distillable_page_utils.h"
#include "components/web_distiller/core/experiments.h"
#include "components/web_distiller/core/url_utils.h"
#include "components/web_distiller/core/web_distiller_features.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"

namespace {

constexpr char kEligibilityResultHistogram[] =
    "DomDistiller.Android.Eligibility.Result";
constexpr char kEligibilityLatencyHistogram[] =
    "DomDistiller.Android.Eligibility.Latency";

optimization_guide::OptimizationGuideDecider* RegisterOptimizationType(
    optimization_guide::OptimizationGuideDecider* optimization_guide_decider) {
  if (optimization_guide_decider) {
    optimization_guide_decider->RegisterOptimizationTypes(
        {optimization_guide::proto::READER_MODE_ELIGIBLE});
  }
  return optimization_guide_decider;
}

void ReportDistillability(content::WebContents* web_contents,
                          bool is_distillable) {
  web_distiller::DistillabilityDriver::CreateForWebContents(web_contents);
  web_distiller::DistillabilityResult distillability_result;
  distillability_result.is_distillable = is_distillable;
  distillability_result.is_last = true;
  distillability_result.is_long_article = false;
  distillability_result.is_mobile_friendly = false;
  web_distiller::DistillabilityDriver::FromWebContents(web_contents)
      ->OnDistillability(distillability_result);
}

}  // namespace

ReaderModeEligibilityTabHelper::ReaderModeEligibilityTabHelper(
    content::WebContents* web_contents,
    optimization_guide::OptimizationGuideDecider* optimization_guide_decider)
    : content::WebContentsObserver(web_contents),
      // Unretained is safe because `decider_` is owned by this object.
      decider_(*this,
               RegisterOptimizationType(optimization_guide_decider),
               base::Milliseconds(
                   web_distiller::kReaderModeEligibilityStartDelayMs.Get()),
               base::BindRepeating(
                   &ReaderModeEligibilityTabHelper::OnEligibilityResult,
                   base::Unretained(this))) {}

ReaderModeEligibilityTabHelper::~ReaderModeEligibilityTabHelper() = default;

void ReaderModeEligibilityTabHelper::DOMContentLoaded(
    content::RenderFrameHost* render_frame_host) {
  if (!render_frame_host->IsInPrimaryMainFrame()) {
    return;
  }
  StartDecision();
}

void ReaderModeEligibilityTabHelper::PrimaryPageChanged(content::Page& page) {
  decider_.Cancel();
}

GURL ReaderModeEligibilityTabHelper::GetLastCommittedURL() const {
  return web_contents()->GetLastCommittedURL();
}

bool ReaderModeEligibilityTabHelper::IsContentHTML() const {
  return web_contents()->GetContentsMimeType() == "text/html";
}

void ReaderModeEligibilityTabHelper::ExecuteScript(
    const std::string& script,
    base::OnceCallback<void(const base::Value*)> callback) {
  // Same isolated world as RunHeuristicsOnWebContents(). The raw value is
  // passed through so a non-bool result maps to kMalformedResponse.
  web_contents()->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      base::UTF8ToUTF16(script),
      base::BindOnce([](base::OnceCallback<void(const base::Value*)> callback,
                        base::Value value) { std::move(callback).Run(&value); },
                     std::move(callback)),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void ReaderModeEligibilityTabHelper::StartDecision() {
  if (web_contents()->GetPrimaryMainFrame()->IsErrorDocument()) {
    return;
  }
  const GURL& url = web_contents()->GetLastCommittedURL();
  if (!web_distiller::url_utils::IsUrlDistillable(url)) {
    return;
  }
  switch (web_distiller::GetDistillerHeuristicsType()) {
    case web_distiller::DistillerHeuristicsType::ALWAYS_TRUE:
      ReportDistillability(web_contents(), /*is_distillable=*/true);
      return;
    case web_distiller::DistillerHeuristicsType::NONE:
      return;
    case web_distiller::DistillerHeuristicsType::OG_ARTICLE:
    case web_distiller::DistillerHeuristicsType::ADABOOST_MODEL:
    case web_distiller::DistillerHeuristicsType::ALL_ARTICLES:
      break;
  }
  decision_start_time_ = base::TimeTicks::Now();
  decider_.Start(url);
}

void ReaderModeEligibilityTabHelper::OnEligibilityResult(
    const GURL& url,
    std::optional<web_distiller::ReaderModeEligibility> result,
    bool is_current_url) {
  if (result.has_value()) {
    base::UmaHistogramEnumeration(kEligibilityResultHistogram, result.value());
    if (is_current_url) {
      base::UmaHistogramMediumTimes(
          kEligibilityLatencyHistogram,
          base::TimeTicks::Now() - decision_start_time_);
    }
  }
  if (!is_current_url) {
    return;
  }
  ReportDistillability(
      web_contents(),
      result == web_distiller::ReaderModeEligibility::kReaderModeEligible);
}
