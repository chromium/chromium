// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_tab_helper.h"

#import <algorithm>
#import <map>
#import <ranges>
#import <set>
#import <string>
#import <variant>

#import "base/check.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/metrics/histogram_functions.h"
#import "base/strings/string_util.h"
#import "base/time/time.h"
#import "components/autofill/core/browser/data_manager/autofill_ai/entity_data_manager.h"
#import "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#import "components/autofill/core/browser/data_manager/personal_data_manager.h"
#import "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#import "components/autofill/core/browser/form_structure.h"
#import "components/autofill/core/browser/foundations/autofill_client.h"
#import "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_manager.h"
#import "components/autofill/core/browser/integrators/personal_context/personal_context_autofill_util.h"
#import "components/autofill/core/browser/payments/card_unmask_challenge_option.h"
#import "components/autofill/core/browser/suggestions/payments/payments_suggestion_generator_util.h"
#import "components/autofill/core/browser/suggestions/suggestion.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/autofill/core/browser/ui/payments/card_unmask_authentication_selection_dialog_controller_impl.h"
#import "components/autofill/core/browser/ui/payments/virtual_card_enroll_ui_model.h"
#import "components/autofill/core/common/autofill_features.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_driver_ios.h"
#import "components/autofill/ios/common/features.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/password_manager/core/common/password_manager_features.h"
#import "components/password_manager/ios/password_manager_java_script_feature.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/autofill/model/autofill_ai_save_entity_prompt_model.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_java_script_feature.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_observer.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_pending_prompt_manager.h"
#import "ios/chrome/browser/autofill/model/form_input_suggestions_provider.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/autofill_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/web/public/js_messaging/script_message.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"

namespace {

// Whether the provided field type is one which can trigger the Payments Bottom
// Sheet.
bool IsPaymentsBottomSheetTriggeringField(autofill::FieldType type) {
  switch (type) {
    case autofill::CREDIT_CARD_NAME_FULL:
    case autofill::CREDIT_CARD_NUMBER:
    case autofill::CREDIT_CARD_EXP_MONTH:
    case autofill::CREDIT_CARD_EXP_2_DIGIT_YEAR:
    case autofill::CREDIT_CARD_EXP_4_DIGIT_YEAR:
    case autofill::CREDIT_CARD_EXP_DATE_2_DIGIT_YEAR:
    case autofill::CREDIT_CARD_EXP_DATE_4_DIGIT_YEAR:
    case autofill::CREDIT_CARD_VERIFICATION_CODE:
    case autofill::CREDIT_CARD_STANDALONE_VERIFICATION_CODE:
      return true;
    default:
      return false;
  }
}

// Returns true if there is any credit card suggestion in the `suggestions`.
bool HasAnyCreditCardSuggestion(NSArray<FormSuggestion*>* suggestions) {
  for (FormSuggestion* suggestion in suggestions) {
    if (suggestion.type == autofill::SuggestionType::kCreditCardEntry ||
        suggestion.type == autofill::SuggestionType::kVirtualCreditCardEntry) {
      return true;
    }
  }
  return false;
}

// Returns true if the first suggestion is the save-and-fill suggestion.
bool HasScanCardSaveAndFillSuggestion(NSArray<FormSuggestion*>* suggestions) {
  return [suggestions count] >= 1 &&
         suggestions[0].type ==
             autofill::SuggestionType::kSaveAndFillCreditCardEntry;
}

// Records the histograms related to the outcome of triggering the
// Payments Bottom Sheet V3 or the Scan Card and Autofill Bottom Sheet
// (triggered or didn't trigger).
void RecordPaymentsOrScanCardBottomSheetTriggerOutcome(
    bool is_scan_card_flow,
    bool did_trigger,
    base::TimeDelta trigger_walltime) {
  if (did_trigger) {
    base::UmaHistogramTimes(
        is_scan_card_flow ? "IOS.ScanCardBottomSheet.TimeToTrigger.Triggered"
                          : "IOS.PaymentsBottomSheetV3.TimeToTrigger.Triggered",
        trigger_walltime);
  } else {
    base::UmaHistogramTimes(
        is_scan_card_flow
            ? "IOS.ScanCardBottomSheet.TimeToTrigger.NotTriggered"
            : "IOS.PaymentsBottomSheetV3.TimeToTrigger.NotTriggered",
        trigger_walltime);
  }
  base::UmaHistogramBoolean(is_scan_card_flow
                                ? "IOS.ScanCardBottomSheet.Triggered"
                                : "IOS.PaymentsBottomSheetV3.Triggered",
                            /*sample=*/did_trigger);
}

bool UseListenersInvalidation() {
  return base::FeatureList::IsEnabled(
      kAutofillPaymentsSheetDetachInvalidatedListenersIos);
}

// Returns true if the `renderer_id` is registered in `map` for `frame_id`.
bool IsRendererIdRegistered(
    const std::map<std::string, std::set<autofill::FieldRendererId>>& map,
    const std::string& frame_id,
    autofill::FieldRendererId renderer_id) {
  auto it = map.find(frame_id);
  return it != map.end() && it->second.contains(renderer_id);
}

// Returns true if `field` has any personal context suggestions.
bool FieldHasPersonalContextSuggestions(
    autofill::AutofillAiManager& ai_manager,
    autofill::EntityDataManager& entity_manager,
    const autofill::FormStructure& form,
    const autofill::AutofillField& field) {
  const std::vector<autofill::Suggestion> suggestions =
      ai_manager.GetSuggestions(form, field);
  auto is_personal_context_suggestion =
      [&entity_manager](const autofill::Suggestion& suggestion) {
        const auto* payload =
            std::get_if<autofill::Suggestion::AutofillAiPayload>(
                &suggestion.payload);

        if (!payload) {
          return false;
        }

        base::optional_ref<const autofill::EntityInstance> entity =
            entity_manager.GetEntityInstance(payload->guid);

        return entity.has_value() &&
               entity->record_type() ==
                   autofill::EntityInstance::RecordType::kPersonalContext;
      };

  return std::ranges::any_of(suggestions, is_personal_context_suggestion);
}

void RecordPaymentsBottomSheetUserGestureStatus(
    PaymentsBottomSheetUserGestureStatus status) {
  base::UmaHistogramEnumeration(kPaymentsBottomSheetUserGestureStatusHistogram,
                                status);
}

PaymentsBottomSheetUserGestureStatus EvaluateUserGestureSufficiency(
    const autofill::FormActivityParams& params,
    const web::ScriptMessage& message) {
  // `is_user_interacting` is necessary because `has_user_gesture` (derived
  // from `event.isTrusted` in JS-land) is true for certain programmatic focus
  // events.
  if (!params.has_user_gesture) {
    return PaymentsBottomSheetUserGestureStatus::kNoUserGesture;
  }
  if (!message.is_user_interacting()) {
    return PaymentsBottomSheetUserGestureStatus::kUserNotInteracting;
  }
  return PaymentsBottomSheetUserGestureStatus::kValidGesture;
}

}  // namespace

AutofillBottomSheetTabHelper::~AutofillBottomSheetTabHelper() = default;

AutofillBottomSheetTabHelper::AutofillBottomSheetTabHelper(
    web::WebState* web_state)
    : web_state_(web_state) {
  frames_manager_observation_.Observe(
      AutofillBottomSheetJavaScriptFeature::GetInstance()->GetWebFramesManager(
          web_state));
  web_state->AddObserver(this);
  pending_prompt_manager_ = std::make_unique<AutofillPendingPromptManager>(
      web_state, commands_handler_);
  if (!IsActorEnabled()) {
    return;
  }
  ActorTabHelper* actor_tab_helper = ActorTabHelper::FromWebState(web_state);
  CHECK(actor_tab_helper);
  actor_control_state_subscription_ =
      actor_tab_helper->AddControlStateChangedCallback(base::BindRepeating(
          &AutofillBottomSheetTabHelper::OnActorControlStateChanged,
          weak_factory_.GetWeakPtr()));
}

// Public methods

void AutofillBottomSheetTabHelper::ShowAutofillAiSaveEntityBottomSheet(
    std::unique_ptr<AutofillAiSaveEntityPromptModel> model) {
  pending_prompt_manager_->ShowSaveEntityPrompt(std::move(model));
}

const AutofillAiSaveEntityPromptModel*
AutofillBottomSheetTabHelper::GetAutofillAiSaveEntityPromptModel() const {
  return pending_prompt_manager_->GetSaveEntityPromptModel();
}

AutofillAiSaveEntityPromptModel*
AutofillBottomSheetTabHelper::GetAutofillAiSaveEntityPromptModel() {
  return pending_prompt_manager_->GetSaveEntityPromptModel();
}

std::unique_ptr<AutofillAiSaveEntityPromptModel>
AutofillBottomSheetTabHelper::TakeAutofillAiSaveEntityPromptModel() {
  return pending_prompt_manager_->TakeSaveEntityPromptModel();
}
void AutofillBottomSheetTabHelper::ShowCardUnmaskAuthenticationSelection(
    std::unique_ptr<
        autofill::CardUnmaskAuthenticationSelectionDialogControllerImpl>
        model_controller) {
  card_unmask_authentication_selection_controller_ =
      std::move(model_controller);
  [commands_handler_ showCardUnmaskAuthentication];
}

void AutofillBottomSheetTabHelper::ShowSaveCardBottomSheet(
    std::unique_ptr<autofill::SaveCardBottomSheetModel> model) {
  pending_prompt_manager_->ShowSaveCardPrompt(std::move(model));
}

void AutofillBottomSheetTabHelper::ShowVirtualCardEnrollmentBottomSheet(
    std::unique_ptr<autofill::VirtualCardEnrollUiModel> model,
    autofill::VirtualCardEnrollmentCallbacks callbacks) {
  virtual_card_enrollment_callbacks_ = std::move(callbacks);
  [commands_handler_ showVirtualCardEnrollmentBottomSheet:std::move(model)
                                           originWebState:web_state_];
}

void AutofillBottomSheetTabHelper::ShowEditAddressBottomSheet() {
  [commands_handler_ showEditAddressBottomSheet];
}

void AutofillBottomSheetTabHelper::SetAutofillBottomSheetHandler(
    id<AutofillCommands> commands_handler) {
  if (!commands_handler && commands_handler_) {
    // If the handler is being cleared, dismiss the edit address bottom sheet
    // if it is currently shown.
    [commands_handler_ dismissEditAddressBottomSheet];
  }
  commands_handler_ = commands_handler;
  pending_prompt_manager_->SetAutofillBottomSheetHandler(commands_handler_);
}

void AutofillBottomSheetTabHelper::SetPasswordGenerationProvider(
    id<PasswordGenerationProvider> generation_provider) {
  generation_provider_ = generation_provider;
}

void AutofillBottomSheetTabHelper::AddObserver(
    autofill::AutofillBottomSheetObserver* observer) {
  observers_.AddObserver(observer);
}

void AutofillBottomSheetTabHelper::RemoveObserver(
    autofill::AutofillBottomSheetObserver* observer) {
  observers_.RemoveObserver(observer);
}

base::WeakPtr<AutofillBottomSheetTabHelper>
AutofillBottomSheetTabHelper::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

void AutofillBottomSheetTabHelper::OnFormMessageReceived(
    const web::ScriptMessage& message) {
  // Ignore in-flight bottom sheet triggers while an actor controls the tab.
  if (ActorTabHelper::IsActorControlled(web_state_)) {
    return;
  }

  autofill::FormActivityParams params;
  if (!commands_handler_ ||
      !autofill::FormActivityParams::FromMessage(message, &params)) {
    return;
  }

  const autofill::FieldRendererId renderer_id = params.field_renderer_id;
  std::string& frame_id = params.frame_id;
  bool is_password_related = IsRendererIdRegistered(
      registered_password_renderer_ids_, frame_id, renderer_id);
  bool is_payments_related = IsRendererIdRegistered(
      registered_payments_renderer_ids_, frame_id, renderer_id);
  bool is_password_generation_related = IsRendererIdRegistered(
      registered_password_generation_renderer_ids_, frame_id, renderer_id);
  bool is_ambient_related = IsRendererIdRegistered(
      registered_ambient_renderer_ids_, frame_id, renderer_id);

  if (is_password_related) {
    ShowCredentialBottomSheet(params);
  } else if (is_payments_related) {
    // Enforce user gesture requirement to prevent focus-jacking by embedded
    // cross-origin frames. Only enforce this for payments because password
    // suggestions are origin-scoped, and opening the sheet on page load is
    // intentionally supported in that flow.
    PaymentsBottomSheetUserGestureStatus user_gesture_status =
        EvaluateUserGestureSufficiency(params, message);
    RecordPaymentsBottomSheetUserGestureStatus(user_gesture_status);
    if (user_gesture_status !=
        PaymentsBottomSheetUserGestureStatus::kValidGesture) {
      // In its current state, the renderer will keep blurring the keyboard on
      // subsequent focus events, so we need to detach listeners. Detaching on
      // only this frame ensures a frame can't use this to block the bottom
      // sheet on other frames.
      auto it = registered_payments_renderer_ids_.find(frame_id);
      if (it != registered_payments_renderer_ids_.end()) {
        DetachListenersForFrame(frame_id, it->second, /*refocus=*/false);
      }
      return;
    }
    MaybeShowPaymentsBottomSheet(params);
  } else if (is_password_generation_related) {
    ShowProactivePasswordGenerationBottomSheet(params);
  }
  // TODO(crbug.com/533502803): Confirm the behavior of prioritising
  // password/payments sheets over the ambient notice. Update this
  // prioritization logic if needed.
  else if (is_ambient_related) {
    ShowAmbientAutofillNotice(params);
  }
}

void AutofillBottomSheetTabHelper::ShowCredentialBottomSheet(
    const autofill::FormActivityParams& params) {
  // Attempt to show the credential suggestions bottom sheet. There is no
  // guarantee that it will be actually shown.
  [commands_handler_ showCredentialBottomSheet:params];
  // Detach the listeners right now since they've filled their purpose of
  // attempting to trigger the bottom sheet upon focusing on the login
  // field, making the listeners inoperative from now on. This helps
  // preventing having rogue listeners preempting the login fields forever
  // because the bottom sheet isn't behaving as expected (e.g. the bottom
  // sheet remains invisible while still waiting on an interaction from the
  // user to detach the listeners). In short, detaching the listeners can't
  // rely on signals from the bottom sheet UI, so we detach right here. There
  // is another mechanism used in the bottom sheet view itself to prevent the
  // keyboard from popping up over the bottom sheet. Postpone refocus for
  // later once the bottom sheet is dismissed.
  DetachPasswordListenersForAllFrames(/*refocus=*/false);
}

void AutofillBottomSheetTabHelper::ShowAmbientAutofillNotice(
    const autofill::FormActivityParams& params) {
  [commands_handler_ showAmbientAutofillNotice:params];

  // Detach listeners immediately to prevent active listeners from hanging
  // around in the JS layer. We keep the field IDs in our tracking set so
  // we don't accidentally re-attach listeners if the page forms get rescanned.
  DetachAmbientAutofillNoticeListenersForAllFrames(/*refocus=*/false);
}

void AutofillBottomSheetTabHelper::MaybeShowPaymentsBottomSheet(
    const autofill::FormActivityParams& params) {
  // First try to retrieve credit card suggestions before considering triggering
  // the payments bottom sheet. Credit card suggestions are a good proxy for
  // knowing that the type of the field is "settled" since we know that PWM was
  // tested for suggestions (including the server predictions) before getting
  // the credit card suggestions.

  if (!web_state_) {
    return;
  }
  FormSuggestionTabHelper* tabHelper =
      FormSuggestionTabHelper::FromWebState(web_state_);
  if (!tabHelper) {
    return;
  }
  id<FormInputSuggestionsProvider> provider =
      tabHelper->GetAccessoryViewProvider();

  // This is enforced upstream. Verify the invariant here because otherwise
  // we will get unexpected behavior, including silent failures, later on.
  CHECK(params.has_user_gesture);

  auto completion = base::CallbackToBlock(
      base::BindOnce(&AutofillBottomSheetTabHelper::
                         OnSuggestionsRetrievedForPaymentsBottomSheet,
                     suggestion_request_weak_factory_.GetWeakPtr(), params,
                     base::TimeTicks::Now()));
  [provider retrieveSuggestionsForForm:params
                              webState:web_state_
              accessoryViewUpdateBlock:completion];

  // Detach the listeners immediately since there is no guarantee that
  // ShowPaymentsBottomSheet() will be called to trigger the sheet.
  DetachPaymentsListenersForAllFrames();
}

void AutofillBottomSheetTabHelper::OnSuggestionsRetrievedForPaymentsBottomSheet(
    const autofill::FormActivityParams& params,
    base::TimeTicks start_timestamp,
    NSArray<FormSuggestion*>* suggestions,
    id<FormInputSuggestionsProvider> provider) {
  auto trigger_walltime = base::TimeTicks::Now() - start_timestamp;

  bool is_scan_card_flow = HasScanCardSaveAndFillSuggestion(suggestions);
  bool has_cc_suggestions = HasAnyCreditCardSuggestion(suggestions);

  RecordPaymentsOrScanCardBottomSheetTriggerOutcome(
      is_scan_card_flow, is_scan_card_flow || has_cc_suggestions,
      trigger_walltime);

  if (is_scan_card_flow) {
    ShowScanCardSaveAndFillBottomSheet(params, suggestions[0]);
  } else if (has_cc_suggestions) {
    ShowPaymentsBottomSheet(params);
  } else {
    // Give back the preempted focus to the keyboard if the sheet cannot be
    // triggered.
    RefocusElementIfNeeded(params.frame_id);
  }
}

void AutofillBottomSheetTabHelper::ShowPaymentsBottomSheet(
    const autofill::FormActivityParams& params) {
  for (auto& observer : observers_) {
    observer.WillShowPaymentsBottomSheet(params);
  }
  [commands_handler_ showPaymentsBottomSheet:params];
}

void AutofillBottomSheetTabHelper::ShowScanCardSaveAndFillBottomSheet(
    const autofill::FormActivityParams& params,
    FormSuggestion* suggestion) {
  for (auto& observer : observers_) {
    observer.WillShowPaymentsBottomSheet(params);
  }
  [commands_handler_ showScanCardSaveAndFillBottomSheet:params
                                             suggestion:suggestion];
}

void AutofillBottomSheetTabHelper::ShowProactivePasswordGenerationBottomSheet(
    const autofill::FormActivityParams& params) {
  if (!web_state_) {
    return;
  }

  // Detach the listeners right away to make sure they're always
  // cleaned up to avoid issues with rogue listeners, see the documentation in
  // ShowCredentialBottomSheet() for more details. Postpone refocus for
  // later once the bottom sheet is dismissed.
  DetachPasswordGenerationListenersForAllFrames();

  web::WebFrame* frame =
      password_manager::PasswordManagerJavaScriptFeature::GetInstance()
          ->GetWebFramesManager(web_state_)
          ->GetFrameWithId(params.frame_id);
  if (!frame) {
    return;
  }
  [generation_provider_
      triggerPasswordGenerationForFormId:params.form_renderer_id
                         fieldIdentifier:params.field_renderer_id
                                 inFrame:frame->AsWeakPtr()
                               proactive:YES];
}

void AutofillBottomSheetTabHelper::AttachPasswordListeners(
    const std::vector<autofill::FieldRendererId>& renderer_ids,
    const std::string& frame_id) {
  if (HasReachedCredentialBottomSheetDismissLimit()) {
    // Do not allow displaying the sheet if silenced.
    return;
  }

  AttachListeners(renderer_ids, registered_password_renderer_ids_, frame_id,
                  /*allow_autofocus=*/true, /*only_new=*/true);
}

void AutofillBottomSheetTabHelper::AttachPasswordGenerationListeners(
    const std::vector<autofill::FieldRendererId>& renderer_ids,
    const std::string& frame_id) {
  // Verify that the proactive password generation bottom sheet hasn't been
  // dismissed too many times.
  if (HasReachedPasswordGenerationDismissLimit()) {
    return;
  }

  AttachListeners(renderer_ids, registered_password_generation_renderer_ids_,
                  frame_id, /*allow_autofocus=*/true, /*only_new=*/true);
}

void AutofillBottomSheetTabHelper::AttachListeners(
    const std::vector<autofill::FieldRendererId>& renderer_ids,
    std::map<std::string, std::set<autofill::FieldRendererId>>&
        registered_renderer_ids_by_frame,
    const std::string& frame_id,
    bool allow_autofocus,
    bool only_new) {
  // Skip frame lookup and avoid inserting empty map entries when `web_state_`
  // was destroyed or there are no fields to observe.
  if (!web_state_ || renderer_ids.empty()) {
    return;
  }

  web::WebFramesManager* webFramesManager =
      AutofillBottomSheetJavaScriptFeature::GetInstance()->GetWebFramesManager(
          web_state_);

  web::WebFrame* frame = webFramesManager->GetFrameWithId(frame_id);
  if (!frame) {
    // Frame may have detached before async form or credential predictions
    // completed; avoid inserting an empty map entry for a gone frame.
    return;
  }

  std::set<autofill::FieldRendererId>& registered_renderer_ids =
      registered_renderer_ids_by_frame[frame_id];

  // Transfer the renderer IDs to a set so that they are sorted and unique.
  std::set<autofill::FieldRendererId> sorted_renderer_ids(renderer_ids.begin(),
                                                          renderer_ids.end());
  // Get vector of new renderer IDs which aren't already registered.
  std::vector<autofill::FieldRendererId> new_renderer_ids;
  std::ranges::set_difference(sorted_renderer_ids, registered_renderer_ids,
                              std::back_inserter(new_renderer_ids));

  if (!new_renderer_ids.empty()) {
    // Add new renderer IDs to the list of registered renderer IDs.
    std::copy(
        new_renderer_ids.begin(), new_renderer_ids.end(),
        std::inserter(registered_renderer_ids, registered_renderer_ids.end()));
  }

  // Only attach the new renderer ids if `only_new` is true, attach all the
  // `renderer_ids` passed to AttachListeners() otherwise. The renderer will
  // end up just attaching the listeners to the elements that do not have a
  // listener yet, which includes the elements that had a listener in the past
  // but that were detached, so these elements will have a listener attached
  // again.
  auto& rendered_ids_to_attach = only_new ? new_renderer_ids : renderer_ids;

  if (!rendered_ids_to_attach.empty()) {
    active_listener_renderer_ids_by_frame_[frame_id].insert(
        rendered_ids_to_attach.begin(), rendered_ids_to_attach.end());
    if (!ActorTabHelper::IsActorControlled(web_state_)) {
      AttachListenersInJavaScript(frame_id, rendered_ids_to_attach,
                                  allow_autofocus);
    }
  }
}

void AutofillBottomSheetTabHelper::AttachListenersInJavaScript(
    const std::string& frame_id,
    const std::vector<autofill::FieldRendererId>& renderer_ids,
    bool allow_autofocus) {
  if (!web_state_ || renderer_ids.empty()) {
    return;
  }

  web::WebFramesManager* web_frames_manager =
      AutofillBottomSheetJavaScriptFeature::GetInstance()->GetWebFramesManager(
          web_state_);
  web::WebFrame* frame = web_frames_manager->GetFrameWithId(frame_id);
  if (!frame) {
    return;
  }

  AutofillBottomSheetJavaScriptFeature::GetInstance()->AttachListeners(
      renderer_ids, frame, allow_autofocus);
}

void AutofillBottomSheetTabHelper::DetachPasswordListeners(
    const std::string& frame_id,
    bool refocus) {
  auto it = registered_password_renderer_ids_.find(frame_id);
  if (it == registered_password_renderer_ids_.end()) {
    // Password queries invoke this even on frames that never attached password
    // listeners. Avoid inserting an empty map entry; `DetachListenersForFrame`
    // will only run JS if `refocus` is true.
    DetachListenersForFrame(frame_id, /*renderer_ids=*/{}, refocus);
    return;
  }

  DetachListenersForFrame(frame_id, it->second, refocus);
}

void AutofillBottomSheetTabHelper::DetachPasswordListenersForAllFrames(
    bool refocus) {
  for (auto& registered_renderer_ids : registered_password_renderer_ids_) {
    DetachListenersForFrame(registered_renderer_ids.first,
                            registered_renderer_ids.second, refocus);
  }
}

void AutofillBottomSheetTabHelper::
    DetachPasswordGenerationListenersForAllFrames() {
  for (auto& registered_renderer_ids :
       registered_password_generation_renderer_ids_) {
    DetachListenersForFrame(registered_renderer_ids.first,
                            registered_renderer_ids.second, /*refocus=*/false);
  }
}

void AutofillBottomSheetTabHelper::DetachPaymentsListenersForAllFrames() {
  for (auto& registered_renderer_ids : registered_payments_renderer_ids_) {
    DetachListenersForFrame(registered_renderer_ids.first,
                            registered_renderer_ids.second, /*refocus=*/false);
  }
}

void AutofillBottomSheetTabHelper::
    DetachAmbientAutofillNoticeListenersForAllFrames(bool refocus) {
  for (auto& registered_renderer_ids : registered_ambient_renderer_ids_) {
    DetachListenersForFrame(registered_renderer_ids.first,
                            registered_renderer_ids.second, refocus);
  }
}

void AutofillBottomSheetTabHelper::DetachListenersForFrame(
    const std::string& frame_id,
    const std::set<autofill::FieldRendererId>& renderer_ids,
    bool refocus) {
  if (!renderer_ids.empty()) {
    auto it = active_listener_renderer_ids_by_frame_.find(frame_id);
    if (it != active_listener_renderer_ids_by_frame_.end()) {
      for (auto id : renderer_ids) {
        it->second.erase(id);
      }
      if (it->second.empty()) {
        active_listener_renderer_ids_by_frame_.erase(it);
      }
    }
  }

  DetachListenersInJavaScript(frame_id, renderer_ids, refocus);
}

void AutofillBottomSheetTabHelper::DetachListenersInJavaScript(
    const std::string& frame_id,
    const std::set<autofill::FieldRendererId>& renderer_ids,
    bool refocus) {
  // Skip frame lookup and JS evaluation when `web_state_` was destroyed, or
  // when there are no listeners to detach and refocusing is not requested.
  if (!web_state_ || (renderer_ids.empty() && !refocus)) {
    return;
  }

  web::WebFramesManager* webFramesManager =
      AutofillBottomSheetJavaScriptFeature::GetInstance()->GetWebFramesManager(
          web_state_);
  web::WebFrame* frame = webFramesManager->GetFrameWithId(frame_id);
  if (!frame) {
    // External or async callers may pass a stale `frame_id` whose frame has
    // already detached, leaving no DOM listeners to detach and no per-frame
    // `lastBlurredElement_` to refocus.
    return;
  }
  AutofillBottomSheetJavaScriptFeature::GetInstance()->DetachListeners(
      renderer_ids, frame, refocus);
}

void AutofillBottomSheetTabHelper::OnActorControlStateChanged(
    actor::ActorControlState previous_state,
    actor::ActorControlState new_state) {
  if (!web_state_) {
    return;
  }

  const bool was_actor_controlled =
      previous_state == actor::ActorControlState::kActorControlled;
  const bool is_actor_controlled =
      new_state == actor::ActorControlState::kActorControlled;
  if (was_actor_controlled == is_actor_controlled) {
    return;
  }

  // Web state has just been controlled by actor; detach JavaScript listeners.
  if (is_actor_controlled) {
    CancelPendingSuggestionRequests();
    for (const auto& [frame_id, renderer_ids] :
         active_listener_renderer_ids_by_frame_) {
      DetachListenersInJavaScript(frame_id, renderer_ids, /*refocus=*/false);
    }
    return;
  }

  // Actor has just released web state control; re-attach JavaScript listeners.
  for (const auto& [frame_id, renderer_ids] :
       active_listener_renderer_ids_by_frame_) {
    AttachListenersInJavaScript(frame_id,
                                std::vector<autofill::FieldRendererId>(
                                    renderer_ids.begin(), renderer_ids.end()),
                                /*allow_autofocus=*/false);
  }
}

void AutofillBottomSheetTabHelper::RefocusElementIfNeeded(
    const std::string& frame_id) {
  if (!web_state_) {
    return;
  }

  web::WebFramesManager* webFramesManager =
      AutofillBottomSheetJavaScriptFeature::GetInstance()->GetWebFramesManager(
          web_state_);
  web::WebFrame* frame = webFramesManager->GetFrameWithId(frame_id);
  // Fall back to the main frame if the target frame has detached or navigated.
  if (!frame) {
    frame = webFramesManager->GetMainWebFrame();
  }
  if (!frame) {
    return;
  }

  // On iOS 27+, WebKit defers `ElementDidFocus` IPC messages to the next
  // frame/rendering update in WebProcess. Calling `becomeFirstResponder` on
  // `WebViewProxy` synchronously before JavaScript finishes `element.focus()`
  // executes while `WKWebView` still believes no input element is focused.
  // By passing a completion callback to `RefocusElementIfNeeded`, native code
  // waits for JavaScript to set DOM focus and WebKit to flush `ElementDidFocus`
  // IPC to the UIProcess before making `WebViewProxy` the first responder.
  AutofillBottomSheetJavaScriptFeature::GetInstance()->RefocusElementIfNeeded(
      frame, base::BindOnce(
                 [](base::WeakPtr<web::WebState> weak_web_state) {
                   if (weak_web_state && weak_web_state->GetWebViewProxy()) {
                     [weak_web_state->GetWebViewProxy() becomeFirstResponder];
                   }
                 },
                 web_state_->GetWeakPtr()));
}

void AutofillBottomSheetTabHelper::CancelPendingSuggestionRequests() {
  suggestion_request_weak_factory_.InvalidateWeakPtrs();
}

// WebStateObserver:

void AutofillBottomSheetTabHelper::WasShown(web::WebState* web_state) {
  pending_prompt_manager_->WasShown(web_state);
}

void AutofillBottomSheetTabHelper::WasHidden(web::WebState* web_state) {
  CancelPendingSuggestionRequests();
}

void AutofillBottomSheetTabHelper::DidStartNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  CHECK(navigation_context);
  if (navigation_context->IsSameDocument()) {
    return;
  }

  CancelPendingSuggestionRequests();
}

void AutofillBottomSheetTabHelper::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  CHECK(navigation_context);
  pending_prompt_manager_->DidFinishNavigation(web_state, navigation_context);
  if (navigation_context->IsSameDocument() ||
      !navigation_context->HasCommitted()) {
    return;
  }

  CancelPendingSuggestionRequests();

  // Clear all registered renderer IDs.
  registered_password_renderer_ids_.clear();
  registered_payments_renderer_ids_.clear();
  registered_password_generation_renderer_ids_.clear();
  registered_ambient_renderer_ids_.clear();
  active_listener_renderer_ids_by_frame_.clear();
}

void AutofillBottomSheetTabHelper::RenderProcessGone(web::WebState* web_state) {
  CancelPendingSuggestionRequests();

  // Clear all registered renderer IDs.
  registered_password_renderer_ids_.clear();
  registered_payments_renderer_ids_.clear();
  registered_password_generation_renderer_ids_.clear();
  registered_ambient_renderer_ids_.clear();
  active_listener_renderer_ids_by_frame_.clear();
}

void AutofillBottomSheetTabHelper::WebStateDestroyed(web::WebState* web_state) {
  pending_prompt_manager_->WebStateDestroyed(web_state);
  CancelPendingSuggestionRequests();
  actor_control_state_subscription_ = {};
  web_state->RemoveObserver(this);
  frames_manager_observation_.Reset();
  web_state_ = nullptr;
}

// web::WebFramesManager::Observer:
void AutofillBottomSheetTabHelper::WebFrameBecameAvailable(
    web::WebFramesManager* web_frames_manager,
    web::WebFrame* web_frame) {
  auto* driver = autofill::AutofillDriverIOS::FromWebStateAndWebFrame(
      web_state_, web_frame);
  if (!driver) {
    return;
  }
  autofill_manager_observations_.AddObservation(&driver->GetAutofillManager());
}

void AutofillBottomSheetTabHelper::WebFrameBecameUnavailable(
    web::WebFramesManager* web_frames_manager,
    const std::string& frame_id,
    bool removing_all_frames) {
  // Drop tracked renderer IDs for detached or navigated frames; the frame's DOM
  // is already being torn down, so no JavaScript detach call is needed.
  registered_password_renderer_ids_.erase(frame_id);
  registered_payments_renderer_ids_.erase(frame_id);
  registered_ambient_renderer_ids_.erase(frame_id);
  registered_password_generation_renderer_ids_.erase(frame_id);
  active_listener_renderer_ids_by_frame_.erase(frame_id);
}

// autofill::AutofillManager::Observer

void AutofillBottomSheetTabHelper::OnAutofillManagerStateChanged(
    autofill::AutofillManager& manager,
    autofill::AutofillManager::LifecycleState old_state,
    autofill::AutofillManager::LifecycleState new_state) {
  using enum autofill::AutofillManager::LifecycleState;
  switch (new_state) {
    case kInactive:
    case kActive:
    case kPendingReset:
      break;
    case kPendingDeletion:
      autofill_manager_observations_.RemoveObservation(&manager);
      break;
  }
}

void AutofillBottomSheetTabHelper::UpdateListenersForPaymentsForm(
    autofill::AutofillManager& manager,
    autofill::FormGlobalId form_id,
    bool only_new) {
  const autofill::FormStructure* form_structure =
      manager.FindCachedFormById(form_id);
  if (!form_structure) {
    return;
  }

  bool is_cc_form = form_structure->IsCompleteCreditCardForm(
      autofill::FormStructure::CreditCardFormCompleteness::
          kCompleteCreditCardForm);
  bool has_cc_cards =
      !autofill::GetCreditCardsToSuggest(
           manager.client().GetPersonalDataManager().payments_data_manager())
           .empty();

  bool should_attach_listeners =
      is_cc_form &&
      (has_cc_cards ||
       base::FeatureList::IsEnabled(
           autofill::features::kAutofillEnableBottomSheetScanCardAndFill));

  if (!should_attach_listeners && !UseListenersInvalidation()) {
    // Do not detach listeners if they can't be invalidated.
    return;
  }

  // Partition the fields by their frames to attach the listeners.
  std::map<autofill::LocalFrameToken, std::vector<autofill::FieldRendererId>>
      fields_to_attach_by_frame;
  std::map<autofill::LocalFrameToken, std::vector<autofill::FieldRendererId>>
      fields_to_detach_by_frame;

  for (const auto& field : form_structure->fields()) {
    autofill::FieldGlobalId field_id = field->global_id();
    if (should_attach_listeners && IsPaymentsBottomSheetTriggeringField(
                                       field->Type().GetCreditCardType())) {
      fields_to_attach_by_frame[field_id.frame_token].push_back(
          field_id.renderer_id);
    } else if (UseListenersInvalidation()) {
      fields_to_detach_by_frame[field_id.frame_token].push_back(
          field_id.renderer_id);
    }
  }

  if (UseListenersInvalidation()) {
    for (const auto& [frame, renderer_ids] : fields_to_detach_by_frame) {
      std::string renderer_form_frame_id = base::ToLowerASCII(frame.ToString());
      auto it = registered_payments_renderer_ids_.find(renderer_form_frame_id);
      if (it == registered_payments_renderer_ids_.end()) {
        // Skip frames that never registered payments listeners to avoid
        // inserting empty map entries.
        continue;
      }
      auto& registered_ids = it->second;
      std::set<autofill::FieldRendererId> ids_to_detach;
      for (auto id : renderer_ids) {
        if (registered_ids.contains(id)) {
          ids_to_detach.insert(id);
          registered_ids.erase(id);
        }
      }
      if (registered_ids.empty()) {
        registered_payments_renderer_ids_.erase(it);
      }
      if (!ids_to_detach.empty()) {
        DetachListenersForFrame(renderer_form_frame_id, ids_to_detach,
                                /*refocus=*/false);
      }
    }
  }

  for (const auto& [frame, renderer_ids] : fields_to_attach_by_frame) {
    std::string renderer_form_frame_id = base::ToLowerASCII(frame.ToString());
    AttachListeners(renderer_ids, registered_payments_renderer_ids_,
                    renderer_form_frame_id,
                    /*allow_autofocus=*/false, only_new);
  }
}

void AutofillBottomSheetTabHelper::UpdateListenersForAmbientAutofillForm(
    autofill::AutofillManager& manager,
    autofill::FormGlobalId form_id,
    bool only_new) {
  if (!web_state_) {
    return;
  }
  const autofill::FormStructure* form_structure =
      manager.FindCachedFormById(form_id);
  if (!form_structure) {
    return;
  }
  if (!autofill::ShouldShowPersonalContextAmbientAutofillNotice(
          manager.client())) {
    return;
  }

  autofill::AutofillAiManager* ai_manager =
      manager.client().GetAutofillAiManager();
  autofill::EntityDataManager* entity_manager =
      manager.client().GetEntityDataManager();
  if (!ai_manager || !entity_manager) {
    return;
  }

  // Partition the fields by their local frame token to attach listeners per
  // iframe.
  std::map<autofill::LocalFrameToken, std::vector<autofill::FieldRendererId>>
      fields_to_attach_by_frame;
  for (const auto& field : form_structure->fields()) {
    if (!field->Type().GetAutofillAiTypes().empty() &&
        FieldHasPersonalContextSuggestions(*ai_manager, *entity_manager,
                                           *form_structure, *field)) {
      autofill::FieldGlobalId field_id = field->global_id();
      fields_to_attach_by_frame[field_id.frame_token].push_back(
          field->renderer_id());
    }
  }

  for (const auto& [frame, renderer_ids] : fields_to_attach_by_frame) {
    std::string renderer_form_frame_id = base::ToLowerASCII(frame.ToString());
    AttachListeners(renderer_ids, registered_ambient_renderer_ids_,
                    renderer_form_frame_id, /*allow_autofocus=*/false,
                    only_new);
  }
}

void AutofillBottomSheetTabHelper::OnFieldTypesDetermined(
    autofill::AutofillManager& manager,
    autofill::FormGlobalId form_id,
    FieldTypeSource source) {
  UpdateListenersForPaymentsForm(manager, form_id, /*only_new=*/true);
  UpdateListenersForAmbientAutofillForm(manager, form_id, /*only_new=*/true);
}

std::unique_ptr<autofill::CardUnmaskAuthenticationSelectionDialogControllerImpl>
AutofillBottomSheetTabHelper::
    GetCardUnmaskAuthenticationSelectionDialogController() {
  return std::move(card_unmask_authentication_selection_controller_);
}

const autofill::SaveCardBottomSheetModel*
AutofillBottomSheetTabHelper::GetSaveCardBottomSheetModel() const {
  return pending_prompt_manager_->GetSaveCardPromptModel();
}

autofill::SaveCardBottomSheetModel*
AutofillBottomSheetTabHelper::GetSaveCardBottomSheetModel() {
  return pending_prompt_manager_->GetSaveCardPromptModel();
}

std::unique_ptr<autofill::SaveCardBottomSheetModel>
AutofillBottomSheetTabHelper::TakeSaveCardBottomSheetModel() {
  return pending_prompt_manager_->TakeSaveCardPromptModel();
}

autofill::VirtualCardEnrollmentCallbacks
AutofillBottomSheetTabHelper::GetVirtualCardEnrollmentCallbacks() {
  return std::move(virtual_card_enrollment_callbacks_);
}

// Private methods

bool AutofillBottomSheetTabHelper::
    HasReachedCredentialBottomSheetDismissLimit() {
  const PrefService* pref_service =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState())->GetPrefs();
  bool dismissLimitReached =
      pref_service->GetInteger(prefs::kIosPasswordBottomSheetDismissCount) >=
      kCredentialBottomSheetMaxDismissCount;
  base::UmaHistogramBoolean("IOS.IsEnabled.Password.BottomSheet",
                            !dismissLimitReached);
  return dismissLimitReached;
}

bool AutofillBottomSheetTabHelper::HasReachedPasswordGenerationDismissLimit() {
  const PrefService* pref_service =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState())->GetPrefs();
  return pref_service->GetInteger(
             prefs::kIosPasswordGenerationBottomSheetDismissCount) >=
         kPasswordGenerationBottomSheetMaxDismissCount;
}
