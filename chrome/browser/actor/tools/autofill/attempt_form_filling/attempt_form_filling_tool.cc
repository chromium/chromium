// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/autofill/attempt_form_filling/attempt_form_filling_tool.h"

#include <sstream>

#include "base/command_line.h"
#include "base/containers/to_vector.h"
#include "base/functional/callback.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/tools/autofill/attempt_form_filling/attempt_form_filling_tool_metrics.h"
#include "chrome/browser/actor/tools/autofill/attempt_form_filling/attempt_form_filling_tool_request.h"
#include "chrome/browser/actor/tools/click_tool_request.h"
#include "chrome/browser/actor/tools/page_target_util.h"
#include "chrome/browser/actor/tools/sensitive_data_taint.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_logging.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_switches.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/core/browser/actor/actor_form_filling_service.h"
#include "components/autofill/core/browser/integrators/actor/actor_form_filling_types.h"
#include "components/autofill/core/common/unique_ids.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"

namespace actor {

using autofill::ActorFormFillingError;
using autofill::ActorFormFillingRequest;
using autofill::ActorFormFillingSelection;
using autofill::ActorSuggestionId;
using autofill::AutofillClient;
using autofill::ContentAutofillClient;
using autofill::FieldGlobalId;

namespace {

mojom::ActionResultPtr FromServiceError(ActorFormFillingError error) {
  switch (error) {
    case ActorFormFillingError::kAutofillNotAvailable:
      return MakeResult(
          mojom::ActionResultCode::kFormFillingAutofillUnavailable,
          /*requires_page_stabilization=*/false, "Autofill is not available.");
    case ActorFormFillingError::kNoSuggestions:
      return MakeResult(
          mojom::ActionResultCode::kFormFillingNoSuggestionsAvailable,
          /*requires_page_stabilization=*/false,
          "No autofill suggestions available for the fields.");
    case ActorFormFillingError::kNoForm:
      return MakeResult(
          mojom::ActionResultCode::kObservedTargetElementDestroyed,
          /*requires_page_stabilization=*/false,
          "The form was not found or has changed.");
    case ActorFormFillingError::kOther:
      return MakeResult(
          mojom::ActionResultCode::kFormFillingUnknownAutofillError,
          /*requires_page_stabilization=*/false,
          "An unknown error occurred in the form filling service.");
  }
  NOTREACHED();
}

// Taints all documents in the page of `actor_surface_handle` before filling
// form data (payment details, addresses, or contact information). Autofill can
// fill frames other than those of the trigger fields, so the whole page is
// tainted.
void TaintPageForFormFilling(ActorSurfaceHandle actor_surface_handle) {
  if (ActorSurface* actor_surface = actor_surface_handle.Get()) {
    TaintAllDocumentsInPage(
        *actor_surface->GetWebContents()->GetPrimaryMainFrame());
  }
}

}  // namespace

AttemptFormFillingTool::AttemptFormFillingTool(
    TaskId task_id,
    ToolDelegate& tool_delegate,
    ActorSurface& actor_surface,
    std::vector<AttemptFormFillingToolRequest::FormFillingRequest> requests,
    std::string credit_card_opaque_token,
    bool enqueued_click)
    : Tool(task_id, tool_delegate),
      actor_surface_handle_(actor_surface.GetHandle()),
      tool_fill_requests_(std::move(requests)),
      credit_card_opaque_token_(std::move(credit_card_opaque_token)),
      enqueued_click_(enqueued_click) {}

AttemptFormFillingTool::~AttemptFormFillingTool() = default;

void AttemptFormFillingTool::Invoke(DeprecatedToolCallback callback) {
  // `service_fill_requests_` must have been set by TimeOfUseValidation() or
  // otherwise an error was returned by TimeOfUseValidation().
  CHECK(!service_fill_requests_.empty());

  if (base::FeatureList::IsEnabled(features::kGlicActorAutofillPreClick) &&
      !enqueued_click_) {
    if (!tool_fill_requests_.empty() &&
        !tool_fill_requests_[0].trigger_fields.empty()) {
      PageTarget target = tool_fill_requests_[0].trigger_fields[0];

      tool_delegate().EnqueueFollowupAction(
          std::make_unique<AttemptFormFillingToolRequest>(
              actor_surface_handle_, std::move(tool_fill_requests_),
              std::move(credit_card_opaque_token_),
              /*enqueued_click=*/true));

      tool_delegate().EnqueueFollowupAction(std::make_unique<ClickToolRequest>(
          actor_surface_handle_, std::move(target), mojom::ClickType::kLeft,
          mojom::ClickCount::kSingle));

      std::move(callback).Run(MakeOkResult());
      return;
    }
  }

  form_fill_metrics::RecordOnInvokeMetrics();

  if (AutofillClient* client = GetAutofillClient()) {
    JournalDetailsBuilder details;
    details.Add("requests", tool_fill_requests_);
    details.Add("has_credit_card_opaque_token",
                !credit_card_opaque_token_.empty());
    journal().Log(JournalURL(), task_id(), "AttemptFormFillingTool::Invoke",
                  std::move(details).Build());

    if (!credit_card_opaque_token_.empty()) {
      tool_delegate()
          .GetActorFormFillingService()
          .RetrieveSuggestionForCreditCardOpaqueToken(
              *client, service_fill_requests_, credit_card_opaque_token_,
              base::BindOnce(
                  &AttemptFormFillingTool::OnCreditCardSuggestionRetrieved,
                  weak_factory_.GetWeakPtr(), std::move(callback)));
      return;
    }

    tool_delegate().GetActorFormFillingService().GetSuggestions(
        *client, service_fill_requests_,
        base::BindOnce(&AttemptFormFillingTool::OnSuggestionsRetrieved,
                       weak_factory_.GetWeakPtr(), std::move(callback)));
  }
}

void AttemptFormFillingTool::Validate(DeprecatedToolCallback callback) {
  if (!credit_card_opaque_token_.empty()) {
    const bool has_non_credit_card = std::ranges::any_of(
        tool_fill_requests_,
        [](const AttemptFormFillingToolRequest::FormFillingRequest& req) {
          return req.requested_data !=
                 AttemptFormFillingToolRequest::RequestedData::kCreditCard;
        });
    if (has_non_credit_card) {
      std::move(callback).Run(
          MakeResult(mojom::ActionResultCode::kArgumentsInvalid,
                     /*requires_page_stabilization=*/false,
                     "Credit card opaque token cannot be combined with address "
                     "requests."));
      return;
    }
  }
  std::move(callback).Run(MakeOkResult());
}

mojom::ActionResultPtr AttemptFormFillingTool::TimeOfUseValidation(
    const optimization_guide::proto::AnnotatedPageContent* last_observation) {
  // TimeOfUseValidation() is only invoked once, so `service_fill_requests_`
  // will be empty since AttemptFormFillingTool construction.
  CHECK(service_fill_requests_.empty());

  if (!last_observation) {
    return MakeResult(mojom::ActionResultCode::kFormFillingNoLastTabObservation,
                      /*requires_page_stabilization=*/false,
                      "AttemptFormFillingTool: last tab observation is null.");
  }

  for (const auto& request : tool_fill_requests_) {
    std::vector<FieldGlobalId> field_ids;
    for (const auto& trigger_field : request.trigger_fields) {
      FieldGlobalId current_field_id = GetFieldIdFromPageTarget(
          last_observation, actor_surface_handle_, trigger_field);
      if (!current_field_id) {
        return MakeResult(mojom::ActionResultCode::kFormFillingFieldNotFound,
                          /*requires_page_stabilization=*/false,
                          "Trigger field not found.");
      }
      field_ids.push_back(current_field_id);
    }
    if (field_ids.empty()) {
      return MakeResult(mojom::ActionResultCode::kArgumentsInvalid,
                        /*requires_page_stabilization=*/false,
                        "At least one trigger field must be provided.");
    }
    service_fill_requests_.emplace_back(
        request.requested_data, std::move(field_ids), request.section_label);
  }

  if (service_fill_requests_.empty()) {
    return MakeResult(mojom::ActionResultCode::kArgumentsInvalid,
                      /*requires_page_stabilization=*/false,
                      "At least one form filling requests must be provided.");
  }
  return MakeOkResult();
}

std::string AttemptFormFillingTool::DebugString() const {
  std::stringstream out;
  out << "AttemptFormFillingTool([";
  for (const auto& form_filling_request : tool_fill_requests_) {
    out << static_cast<int>(form_filling_request.requested_data) << ", ";
  }
  out << "], has_token="
      << (!credit_card_opaque_token_.empty() ? "true" : "false") << ")";
  return out.str();
}

std::string AttemptFormFillingTool::JournalEvent() const {
  return "AttemptFormFillingTool";
}

std::unique_ptr<ObservationDelayController>
AttemptFormFillingTool::GetObservationDelayer(
    ObservationDelayController::PageStabilityConfig page_stability_config) {
  content::RenderFrameHost* rfh =
      actor_surface_handle_.Get()->GetWebContents()->GetPrimaryMainFrame();
  return std::make_unique<ObservationDelayController>(
      *rfh, task_id(), journal(), std::move(page_stability_config));
}

ActorSurfaceHandle AttemptFormFillingTool::GetTargetActorSurface() const {
  return actor_surface_handle_;
}

void AttemptFormFillingTool::OnSuggestionsRetrieved(
    DeprecatedToolCallback invoke_callback,
    base::expected<std::vector<ActorFormFillingRequest>, ActorFormFillingError>
        suggestions_result) {
  const int suggestions_count =
      suggestions_result.has_value() ? suggestions_result.value().size() : 0;
  form_fill_metrics::RecordOnSuggestionsRetrievedMetrics(suggestions_count);

  if (!suggestions_result.has_value()) {
    std::move(invoke_callback)
        .Run(FromServiceError(suggestions_result.error()));
    return;
  }

  // Update service_fill_requests_ to reflect the actual requests returned by
  // the service, which may have been split.
  service_fill_requests_.clear();
  for (const ActorFormFillingRequest& request : suggestions_result.value()) {
    service_fill_requests_.emplace_back(request.requested_data,
                                        std::vector<FieldGlobalId>{});
  }

  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kAttemptFormFillingToolSkipsUI)) {
    DirectlyFillSuggestions(
        std::move(invoke_callback),
        base::ToVector(suggestions_result.value(),
                       [](const ActorFormFillingRequest& request) {
                         // `GetSuggestions` aborts with `kNoSuggestions` if any
                         // form section has no suggestions. Therefore, every
                         // request is guaranteed to have suggestions.
                         CHECK_GT(request.suggestions.size(), 0u);
                         return request.suggestions[0].id;
                       }));
    return;
  }

  tool_delegate().RequestToShowAutofillSuggestions(
      std::move(*suggestions_result), weak_factory_.GetWeakPtr(),
      base::BindOnce(&AttemptFormFillingTool::OnSuggestionsSelected,
                     weak_factory_.GetWeakPtr(), std::move(invoke_callback)));
}

void AttemptFormFillingTool::OnCreditCardSuggestionRetrieved(
    DeprecatedToolCallback invoke_callback,
    base::expected<ActorSuggestionId, ActorFormFillingError>
        suggestion_id_result) {
  form_fill_metrics::RecordOnSuggestionsRetrievedMetrics(
      suggestion_id_result.has_value() ? 1 : 0);

  if (!suggestion_id_result.has_value()) {
    std::move(invoke_callback)
        .Run(FromServiceError(suggestion_id_result.error()));
    return;
  }

  DirectlyFillSuggestions(std::move(invoke_callback), {*suggestion_id_result});
}

void AttemptFormFillingTool::DirectlyFillSuggestions(
    DeprecatedToolCallback invoke_callback,
    base::span<const ActorSuggestionId> suggestion_ids) {
  if (!actor_surface_handle_.Get()) {
    std::move(invoke_callback)
        .Run(MakeResult(mojom::ActionResultCode::kTabWentAway));
    return;
  }

  AutofillClient* client = GetAutofillClient();
  if (!client) {
    std::move(invoke_callback)
        .Run(
            MakeResult(mojom::ActionResultCode::kFormFillingAutofillUnavailable,
                       /*requires_page_stabilization=*/false,
                       "Autofill is not available."));
    return;
  }

  TaintPageForFormFilling(actor_surface_handle_);
  // Follow the Chat UI behavior of filling each form section one at a time.
  for (size_t i = 0; i < suggestion_ids.size(); ++i) {
    tool_delegate().GetActorFormFillingService().FillForm(
        *client, static_cast<int>(i),
        ActorFormFillingSelection(suggestion_ids[i]));
  }

  std::vector<webui::mojom::FormFillingResponsePtr> selected_suggestions =
      base::ToVector(suggestion_ids, [](ActorSuggestionId suggestion_id) {
        return webui::mojom::FormFillingResponse::New(
            base::NumberToString(suggestion_id.value()));
      });

  OnSuggestionsSelected(
      std::move(invoke_callback),
      webui::mojom::SelectAutofillSuggestionsDialogResponse::New(
          task_id().value(),
          webui::mojom::SelectAutofillSuggestionsDialogResult::
              NewSelectedSuggestions(std::move(selected_suggestions))));
}

void AttemptFormFillingTool::OnSuggestionsSelected(
    DeprecatedToolCallback invoke_callback,
    webui::mojom::SelectAutofillSuggestionsDialogResponsePtr dialog_response) {
  if (dialog_response->result->is_error_reason()) {
    std::move(invoke_callback)
        .Run(MakeResult(mojom::ActionResultCode::kFormFillingDialogError,
                        /*requires_page_stabilization=*/false,
                        "Showing suggestions to the user failed."));
    return;
  }
  if (dialog_response->result->get_selected_suggestions().empty()) {
    std::move(invoke_callback)
        .Run(MakeResult(mojom::ActionResultCode::kFormFillingDialogError,
                        /*requires_page_stabilization=*/false,
                        "Dialog response contains no selected suggestions."));
    return;
  }
  std::vector<ActorFormFillingSelection> selection_response;
  for (const auto& response :
       dialog_response->result->get_selected_suggestions()) {
    uint32_t id = 0;
    if (!base::StringToUint(response->selected_suggestion_id, &id)) {
      std::move(invoke_callback)
          .Run(MakeResult(
              mojom::ActionResultCode::kFormFillingInvalidSuggestionId,
              /*requires_page_stabilization=*/false,
              "Invalid suggestion ID received."));
      return;
    }
    ActorFormFillingSelection selection;
    selection.selected_suggestion_id = ActorSuggestionId(id);
    selection_response.push_back(std::move(selection));
  }
  AutofillClient* client = GetAutofillClient();
  if (!client) {
    std::move(invoke_callback)
        .Run(MakeResult(mojom::ActionResultCode::kTabWentAway));
    return;
  }
  TaintPageForFormFilling(actor_surface_handle_);
  tool_delegate().GetActorFormFillingService().FillSuggestions(
      *client, std::move(selection_response),
      base::BindOnce([](base::expected<
                         std::string, autofill::ActorFormFillingError> result) {
        return result.has_value()
                   ? MakeOkResultWithMessage(
                         /*requires_page_stabilization=*/true, result.value())
                   : FromServiceError(result.error());
      }).Then(std::move(invoke_callback)));
}

bool AttemptFormFillingTool::OnFormPresented(
    webui::mojom::AutofillSuggestionDialogOnFormPresentedParamsPtr params) {
  AutofillClient* client = GetAutofillClient();
  if (!client) {
    return true;
  }
  if (params->form_filling_request_index < 0) {
    return false;
  }
  size_t request_index =
      static_cast<size_t>(params->form_filling_request_index);
  if (request_index >= service_fill_requests_.size()) {
    return false;
  }

  form_fill_metrics::RecordOnSuggestionPresentedMetrics(
      /*is_first=*/request_index == 0,
      service_fill_requests_[request_index].requested_data);
  tool_delegate().GetActorFormFillingService().ScrollToForm(*client,
                                                            request_index);
  return true;
}

void AttemptFormFillingTool::OnFormPreviewChanged(
    webui::mojom::AutofillSuggestionDialogOnFormPreviewChangedParamsPtr
        params) {
  AutofillClient* client = GetAutofillClient();
  if (!client) {
    return;
  }
  if (params->response) {
    uint32_t id = 0;
    if (base::StringToUint(params->response->selected_suggestion_id, &id)) {
      tool_delegate().GetActorFormFillingService().PreviewForm(
          *client, params->form_filling_request_index, ActorSuggestionId(id));
    }
  } else {
    tool_delegate().GetActorFormFillingService().ClearFormPreview(
        *client, params->form_filling_request_index);
  }
}

bool AttemptFormFillingTool::OnFormConfirmed(
    webui::mojom::AutofillSuggestionDialogOnFormConfirmedParamsPtr params) {
  AutofillClient* client = GetAutofillClient();
  if (!client) {
    return true;
  }
  if (params->form_filling_request_index < 0) {
    return false;
  }
  size_t request_index =
      static_cast<size_t>(params->form_filling_request_index);
  if (request_index >= service_fill_requests_.size()) {
    return false;
  }
  uint32_t id = 0;
  if (!base::StringToUint(params->response->selected_suggestion_id, &id)) {
    return false;
  }

  form_fill_metrics::RecordOnSuggestionConfirmedMetrics(
      /*is_last=*/request_index == service_fill_requests_.size() - 1,
      service_fill_requests_[request_index].requested_data);
  TaintPageForFormFilling(actor_surface_handle_);
  ActorFormFillingSelection selection;
  selection.selected_suggestion_id = ActorSuggestionId(id);
  tool_delegate().GetActorFormFillingService().FillForm(
      *client, params->form_filling_request_index, std::move(selection));
  return true;
}

AutofillClient* AttemptFormFillingTool::GetAutofillClient() {
  ActorSurface* actor_surface = actor_surface_handle_.Get();
  if (!actor_surface) {
    return nullptr;
  }
  return ContentAutofillClient::FromWebContents(
      actor_surface->GetWebContents());
}

}  // namespace actor
