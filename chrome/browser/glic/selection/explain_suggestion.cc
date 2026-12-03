// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/selection/explain_suggestion.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "chrome/browser/glic/selection/selection_overlay_controller.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/selection/mojom/action.mojom.h"
#include "chrome/grit/generated_resources.h"
#include "components/optimization_guide/core/feature_registry/feature_keys.h"
#include "components/optimization_guide/core/model_execution/remote_model_executor.h"
#include "components/optimization_guide/core/model_quality/model_quality_log_entry.h"
#include "components/optimization_guide/core/optimization_guide_util.h"
#include "components/optimization_guide/proto/features/smart_selection_suggestions.pb.h"
#include "components/search_engines/template_url_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace glic {

namespace {

content::RenderFrameHost* GetOverlayMainFrame(tabs::TabInterface& tab) {
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab.GetContents());
  return controller ? controller->GetOverlayMainFrame() : nullptr;
}

}  // namespace

ExplainSuggestion::ExplainSuggestion(
    tabs::TabInterface& tab,
    optimization_guide::proto::QuickAnswersRequest request)
    : tab_(tab), request_(std::move(request)), fre_(tab) {
  // Unretained is safe: `this` owns the binder.
  SetInterface<selection::ExplainFulfillment>(
      base::BindRepeating(&ExplainSuggestion::Bind, base::Unretained(this)));
}

ExplainSuggestion::~ExplainSuggestion() = default;

ExplainSuggestion::ToolId ExplainSuggestion::GetToolId() const {
  return optimization_guide::proto::SMART_SELECTION_TOOL_QUICK_ANSWERS;
}

const std::u16string& ExplainSuggestion::GetLabel() const {
  return label_;
}

void ExplainSuggestion::OnSuggestionPresented() {
  base::RecordAction(
      base::UserMetricsAction("SmartSelection.QuickAnswers.ExplainChipShown"));
}

void ExplainSuggestion::OnSuggestionExecuted() {
  base::RecordAction(base::UserMetricsAction(
      "SmartSelection.QuickAnswers.ExplainChipClicked"));
}

::selection::mojom::ActionPtr ExplainSuggestion::GetAction() const {
  return ::selection::mojom::Action::NewInlineFulfillment(
      ::selection::mojom::InlineFulfillment::New("explain_fulfillment.js"));
}

void ExplainSuggestion::RequestConsent(RequestConsentCallback callback) {
  if (ExplainSuggestionFre::IsAccepted(tab_->GetProfile())) {
    std::move(callback).Run(true);
    return;
  }
  fre_.Show(std::move(callback));
}

void ExplainSuggestion::GetExplanation(GetExplanationCallback callback) {
  weak_ptr_factory_.InvalidateWeakPtrs();
  explanation_request_start_time_ = base::TimeTicks();
  if (pending_callback_) {
    std::move(pending_callback_)
        .Run(l10n_util::GetStringUTF8(IDS_GLIC_ERROR_NOTICE));
  }

  // The card asks for consent first; this keeps a misbehaving overlay from
  // sending the selection to the model without it.
  Profile* profile = tab_->GetProfile();
  if (!ExplainSuggestionFre::IsAccepted(profile)) {
    std::move(callback).Run(l10n_util::GetStringUTF8(IDS_GLIC_ERROR_NOTICE));
    return;
  }

  OptimizationGuideKeyedService* opt_guide =
      OptimizationGuideKeyedServiceFactory::GetForProfile(profile);
  if (!opt_guide) {
    std::move(callback).Run(l10n_util::GetStringUTF8(IDS_GLIC_ERROR_NOTICE));
    return;
  }

  pending_callback_ = std::move(callback);
  opt_guide->ExecuteModel(
      optimization_guide::ModelBasedCapabilityKey::kQuickAnswers, request_,
      /*options=*/{},
      base::BindOnce(&ExplainSuggestion::OnModelExecutionResponse,
                     weak_ptr_factory_.GetWeakPtr(), base::TimeTicks::Now()));
}

void ExplainSuggestion::OnExplanationShown(uint32_t char_count,
                                           uint32_t word_count,
                                           uint32_t link_count) {
  const base::TimeTicks request_start_time =
      std::exchange(explanation_request_start_time_, base::TimeTicks());
  if (request_start_time.is_null()) {
    return;
  }

  // Justification: Selection overlay Quick Answers metrics stay with the other
  // SmartSelection.* metrics and are not split by Glic provider.
  base::UmaHistogramMediumTimes("SmartSelection.QuickAnswers.AnswerLatency",
                                base::TimeTicks::Now() - request_start_time);
  // Justification: Selection overlay Quick Answers metrics stay with the other
  // SmartSelection.* metrics and are not split by Glic provider.
  base::UmaHistogramCounts10000("SmartSelection.QuickAnswers.AnswerLength",
                                base::saturated_cast<int>(char_count));
  // Justification: Selection overlay Quick Answers metrics stay with the other
  // SmartSelection.* metrics and are not split by Glic provider.
  base::UmaHistogramCounts1000("SmartSelection.QuickAnswers.AnswerWordCount",
                               base::saturated_cast<int>(word_count));
  // Justification: Selection overlay Quick Answers metrics stay with the other
  // SmartSelection.* metrics and are not split by Glic provider.
  base::UmaHistogramExactLinear("SmartSelection.QuickAnswers.SearchLinksCount",
                                base::saturated_cast<int>(link_count),
                                /*exclusive_max=*/6);
}

void ExplainSuggestion::OpenTabForSearch(const std::string& query) {
  content::RenderFrameHost* initiator = GetOverlayMainFrame(*tab_);
  if (!initiator) {
    return;
  }
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(tab_->GetProfile());
  CHECK(template_url_service);
  const GURL url =
      template_url_service->GenerateSearchURLForDefaultSearchProvider(
          base::UTF8ToUTF16(query));
  // Empty if there's no default search engine, e.g. turned off by policy.
  if (!url.is_valid()) {
    return;
  }
  // The request comes from the untrusted overlay WebUI. Only open the tab
  // right after a click in the overlay.
  if (!initiator->ConsumeTransientUserActivation()) {
    return;
  }
  base::RecordAction(
      base::UserMetricsAction("SmartSelection.QuickAnswers.SearchLinkClicked"));
  content::OpenURLParams params(
      url, content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  params.user_gesture = true;
  // The overlay is in its own WebContents, so it's the initiator but not the
  // `source_*` frame, which must be in `tab_`'s WebContents.
  params.initiator_origin = initiator->GetLastCommittedOrigin();
  params.initiator_frame_token = initiator->GetFrameToken();
  params.initiator_process_id = initiator->GetProcess()->GetDeprecatedID();
  tab_->GetContents()->OpenURL(params, /*navigation_handle_callback=*/{});
}

void ExplainSuggestion::AskGemini() {
  if (auto* controller =
          SelectionOverlayController::FromTabWebContents(tab_->GetContents())) {
    base::RecordAction(base::UserMetricsAction(
        "SmartSelection.QuickAnswers.CardAskGeminiClicked"));
    // Invoking the endpoint may synchronously close the overlay and destroy
    // `this`.
    controller->InvokeFromSuggestion(
        /*prompt=*/"", ::selection::mojom::PromptEndpointId::kGemini);
  }
}

void ExplainSuggestion::Bind(
    mojo::PendingAssociatedReceiver<selection::ExplainFulfillment> receiver) {
  // Each click shows a new card with its own channel. Drop the old card's.
  weak_ptr_factory_.InvalidateWeakPtrs();
  receiver_.reset();
  explanation_request_start_time_ = base::TimeTicks();
  pending_callback_.Reset();
  fre_.Close();
  receiver_.Bind(std::move(receiver));
}

void ExplainSuggestion::OnModelExecutionResponse(
    base::TimeTicks request_start_time,
    optimization_guide::OptimizationGuideModelExecutionResult result,
    std::unique_ptr<optimization_guide::ModelQualityLogEntry> log_entry) {
  if (!pending_callback_) {
    return;
  }
  if (!result.response.has_value()) {
    std::move(pending_callback_)
        .Run(l10n_util::GetStringUTF8(IDS_GLIC_ERROR_NOTICE));
    return;
  }

  std::optional<optimization_guide::proto::QuickAnswersResponse> response =
      optimization_guide::ParsedAnyMetadata<
          optimization_guide::proto::QuickAnswersResponse>(
          result.response.value());
  if (!response || response->answer().empty()) {
    std::move(pending_callback_)
        .Run(l10n_util::GetStringUTF8(IDS_GLIC_ERROR_NOTICE));
    return;
  }

  explanation_request_start_time_ = request_start_time;
  std::move(pending_callback_).Run(response->answer());
}

}  // namespace glic
