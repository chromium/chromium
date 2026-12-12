// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CONTENT_RENDERER_AUTOFILL_AGENT_H_
#define COMPONENTS_AUTOFILL_CONTENT_RENDERER_AUTOFILL_AGENT_H_

#include <cstdint>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <variant>
#include <vector>

#include "base/compiler_specific.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "base/types/strong_alias.h"
#include "build/build_config.h"
#include "components/autofill/content/common/mojom/autofill_agent.mojom.h"
#include "components/autofill/content/common/mojom/autofill_driver.mojom.h"
#include "components/autofill/content/renderer/email_verification_handler.h"
#include "components/autofill/content/renderer/form_autofill_util.h"
#include "components/autofill/content/renderer/form_cache.h"
#include "components/autofill/content/renderer/form_submission_tracker.h"
#include "components/autofill/content/renderer/frame_bound_timer.h"
#if !BUILDFLAG(IS_ANDROID)
#include "components/autofill/content/renderer/javascript_autofill_tracker.h"
#endif
#include "components/autofill/content/renderer/timing.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/dense_set.h"
#include "components/autofill/core/common/field_data_manager.h"
#include "components/autofill/core/common/form_data_predictions.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "components/autofill/core/common/unique_ids.h"
#include "content/public/renderer/render_frame_observer.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_registry.h"
#include "third_party/blink/public/mojom/scroll/scroll_enums.mojom-forward.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/public/web/web_autofill_client.h"
#include "third_party/blink/public/web/web_autofill_state.h"
#include "third_party/blink/public/web/web_element.h"
#include "third_party/blink/public/web/web_form_control_element.h"
#include "third_party/blink/public/web/web_form_element.h"
#include "third_party/blink/public/web/web_input_element.h"
#include "ui/accessibility/ax_mode.h"

namespace content {
class RenderFrame;
}  // namespace content

namespace autofill {

struct CustomFormControl;
class CustomFormControlAgent;
class CustomFormControlScriptExecutor;
class PasswordAutofillAgent;
class PasswordGenerationAgent;
class SynchronousFormCache;

// AutofillAgent deals with Autofill related communications between Blink and
// the browser.
//
// Each AutofillAgent is associated with exactly one RenderFrame and
// communicates with exactly one ContentAutofillDriver throughout its entire
// lifetime.
//
// AutofillAgent is deleted asynchronously because it may itself take action
// that (via JavaScript) causes the associated RenderFrame's deletion.
// AutofillAgent is pending deletion between OnDestruct() and ~AutofillAgent().
// To handle this state, care must be taken to check for nullptrs:
// - `unsafe_autofill_driver()`
// - `unsafe_render_frame()`
// - `GetDocument()`
//
// This RenderFrame owns all forms and fields in the renderer-browser
// communication:
// - AutofillAgent may assume that forms and fields received in the
//   mojom::AutofillAgent events are owned by that RenderFrame.
// - Conversely, the forms and fields which AutofillAgent passes to
//   mojom::AutofillDriver events must be owned by that RenderFrame.
//
// Note that Autofill encompasses:
// - single text field suggestions, that we usually refer to as Autocomplete,
// - password form fill, referred to as Password Autofill, and
// - entire form fill based on one field entry, referred to as Form Autofill.
class AutofillAgent : public content::RenderFrameObserver,
                      public blink::WebAutofillClient,
                      public mojom::AutofillAgent {
 public:
  static constexpr base::TimeDelta kFormsSeenThrottle = base::Milliseconds(100);

  using ExtractAllDatalists =
      base::StrongAlias<class ExtractAllDatalistsTag, bool>;
  using FocusRequiresScroll =
      base::StrongAlias<class FocusRequiresScrollTag, bool>;
  using QueryPasswordSuggestions =
      base::StrongAlias<class QueryPasswordSuggestionsTag, bool>;
  using SecureContextRequired =
      base::StrongAlias<class SecureContextRequiredTag, bool>;
  using UserGestureRequired =
      base::StrongAlias<class UserGestureRequiredTag, bool>;
  using UsesKeyboardAccessoryForSuggestions =
      base::StrongAlias<class UsesKeyboardAccessoryForSuggestionsTag, bool>;
  using KeyboardAccessoryUsesDynamicPositioning =
      base::StrongAlias<class KeyboardAccessoryUsesDynamicPositioningTag, bool>;

  struct Config {
    // Controls whether or not all datalists shall be extracted into
    // FormFieldData. This feature is enabled when all datalists (instead of
    // only the focused one) shall be extracted and sent to the Android Autofill
    // service when the autofill session is created.
    ExtractAllDatalists extract_all_datalists{false};

    // Controls whether to delay focus handling until scrolling occurs.
    FocusRequiresScroll focus_requires_scroll{true};

    // Controls whether password suggestions are queried programmatically. This
    // is required if the `PasswordAutofillAgent` does not handle password
    // forms and `AutofillDriver` should be informed instead.
    QueryPasswordSuggestions query_password_suggestions{false};

    // Controls whether a secure context is required to query Autofill
    // suggestions.
    SecureContextRequired secure_context_required{false};

    // Controls whether `FormTracker` requires a user gesture in order to pass
    // on information about text field change events to `AutofillAgent`.
    // Bypassing the user gesture check may be required when delegating to
    // Android Autofill, which needs to be notified of every change to the
    // field.
    UserGestureRequired user_gesture_required{true};

    // Is true iff the platform doesn't show any popups but renders the same
    // information in or near the keyboard instead.
    UsesKeyboardAccessoryForSuggestions uses_keyboard_accessory_for_suggestions{
        BUILDFLAG(IS_ANDROID)};

    // Controls whether the keyboard accessory is dynamically positioned near
    // the focused field rather than docked at the bottom of the screen.
    KeyboardAccessoryUsesDynamicPositioning
        keyboard_accessory_uses_dynamic_positioning{false};
  };

  // `PasswordAutofillAgent` and `PasswordGenerationAgent` may be `nullptr`. If
  // they are not, then they are also guaranteed to outlive `AutofillAgent`.
  AutofillAgent(
      content::RenderFrame* render_frame,
      std::unique_ptr<PasswordAutofillAgent> password_autofill_agent,
      std::unique_ptr<PasswordGenerationAgent> password_generation_agent,
      blink::AssociatedInterfaceRegistry* registry);

  AutofillAgent(const AutofillAgent&) = delete;
  AutofillAgent& operator=(const AutofillAgent&) = delete;

  ~AutofillAgent() override;

  void BindPendingReceiver(
      mojo::PendingAssociatedReceiver<mojom::AutofillAgent> pending_receiver);

  // Lets the browser run custom form control scripts in this frame's main
  // world through `mojom::CustomFormControlAgent`, which this registers in
  // `registry`. Requires `features::kAutofillCustomFormControlScripts`. Call at
  // most once.
  void EnableCustomFormControlScripts(
      blink::AssociatedInterfaceRegistry& registry);

  blink::WebDocument GetDocument() const;

  // Callers must not store the returned value longer than a function scope.
  // unsafe_autofill_driver() is nullptr if unsafe_render_frame() is nullptr and
  // the `autofill_driver_` has not been bound yet.
  mojom::AutofillDriver* unsafe_autofill_driver();

  // The RenderFrame* is nullptr while the AutofillAgent is pending deletion,
  // between OnDestruct() and ~AutofillAgent().
  content::RenderFrame* unsafe_render_frame() const {
    return content::RenderFrameObserver::render_frame();
  }

  CallTimerState GetCallTimerState(CallTimerState::CallSite call_site) const;

  // Requests a refill of the initial fill `fill_id`. The callback is called
  // when the first of the following happens:
  // - the refill happens;
  // - the timeout is reached (`kRequestRefillTimeout`);
  // - the `pending_refills_` list is destroyed.
  // In the first event, the callback's argument is `true`; in the other two
  // cases, it is `false`.
  // blink::WebAutofillClient override:
  void RequestRefill(const base::UnguessableToken& fill_id,
                     base::OnceCallback<void(bool)> callback) override;

  // mojom::AutofillAgent:
  void ScrollFieldIntoView(FieldRendererId field_id) override;
  void TriggerFormExtraction(bool force) override;
  void TriggerFormExtractionWithResponse(
      bool force,
      base::OnceCallback<void(bool)> callback) override;
  void ApplyFieldsAction(mojom::FormActionType action_type,
                         mojom::ActionPersistence action_persistence,
                         const std::vector<FormFieldData::FillData>& fields,
                         const FillId& fill_id,
                         bool supports_refill) override;
  void ApplyFieldAction(mojom::FieldActionType action_type,
                        mojom::ActionPersistence action_persistence,
                        FieldRendererId field_id,
                        const std::u16string& value) override;
  void ExtractFormWithField(
      FieldRendererId field_id,
      base::OnceCallback<void(const std::optional<FormData>&)> callback)
      override;
  void ExtractLabeledTextNodeValue(
      const std::u16string& value_regex,
      const std::u16string& label_regex,
      uint32_t number_of_ancestor_levels_to_search,
      base::OnceCallback<void(const std::string&)> callback) override;

  void ExposeDomNodeIds() override;
  void FieldTypePredictionsAvailable(
      const std::vector<FormDataPredictions>& forms) override;
  // Besides cases that "actually" clear the form, this function needs to be
  // called before all filling operations. This is because filled fields are no
  // longer considered previewed - and any state tied to the preview needs to
  // be reset.
  void ClearPreviewedForm() override;
  // Finds potential "Sign in with Google" buttons in the DOM and returns their
  // relevant data. The renderer should perform minimal filtering and leave the
  // decision to the browser.

  void TriggerSuggestions(
      FieldRendererId field_id,
      AutofillSuggestionTriggerSource trigger_source) override;
  void SetSuggestionAvailability(
      FieldRendererId field_id,
      mojom::AutofillSuggestionAvailability suggestion_availability) override;
  void AcceptDataListSuggestion(FieldRendererId field_id,
                                const std::u16string& suggested_value) override;
  void PreviewPasswordSuggestion(const std::u16string& username,
                                 const std::u16string& password) override;
  void PreviewPasswordGenerationSuggestion(
      const std::u16string& password) override;
  void GetPotentialLastFourCombinationsForStandaloneCvc(
      base::OnceCallback<void(const std::vector<std::string>&)>
          potential_matches) override;
  void GetNonceForEmailVerification(
      FieldRendererId email_field_id,
      GetNonceForEmailVerificationCallback callback) override;
  void SendEmailVerificationToken(FieldRendererId email_field_id,
                                  const std::string& email,
                                  const std::string& token) override;
  void ObserveFieldVisibility(
      FieldRendererId field_id,
      mojo::PendingRemote<mojom::AutofillVisibilityObserver> observer) override;

  // Shows Password Manager, password generation, or Autofill suggestions for
  // `element`. This call is asynchronous and may or may not lead to the showing
  // of a suggestion popup (no popup is shown if there are no available
  // suggestions). `form_cache` can be used to optimize form extractions
  // occurring synchronously after this function call.
  void ShowSuggestions(
      const blink::WebFormControlElement& element,
      AutofillSuggestionTriggerSource trigger_source,
      const SynchronousFormCache& form_cache,
      const std::optional<PasswordSuggestionRequest>& password_request);

  // Shows Autofill suggestions for `element` if `element` is a contenteditable.
  void ShowSuggestionsForContentEditable(
      const blink::WebElement& element,
      AutofillSuggestionTriggerSource trigger_source);

  // Fires Mojo messages for a given form submission.
  void FireHostSubmitEvents(const FormData& form_data,
                            mojom::SubmissionSource source);

  // Instructs `form_tracker_` to track the autofilled `element`.
  void TrackAutofilledElement(FieldRendererId field_id);

  // Function that should be called whenever the value of `element` changes due
  // to user input. This is separate from OnTextFieldValueChanged() as that
  // function may trigger UI and should only be called when other UI won't be
  // shown. `form_cache` can be used to optimize form extractions occurring
  // synchronously after this function call.
  void UpdateStateForTextChange(const blink::WebFormControlElement& element,
                                FieldPropertiesFlags flag,
                                const SynchronousFormCache& form_cache);

  // TODO(crbug.com/376628389): Remove.
  void OnTextFieldValueChanged(const blink::WebFormControlElement& element,
                               SynchronousFormCache& form_cache);
  void OnSelectControlSelectionChanged(
      const blink::WebFormControlElement& element,
      SynchronousFormCache& form_cache);

  bool IsPrerendering() const;

  blink::WebFormControlElement last_queried_element() const {
    return form_util::GetFormControlByRendererId(GetDocument(),
                                                 last_queried_element_id_);
  }

  FieldDataManager& field_data_manager() const {
    return *field_data_manager_.get();
  }

  form_util::ButtonTitlesCache* button_titles_cache() {
    return &button_titles_cache_;
  }

  CustomFormControlScriptExecutor* custom_form_control_script_executor();

  // Extracts the `FormData` for the form with `form_id` (or the unowned form if
  // `form_id.is_null()`), including any custom form controls detected by
  // `custom_form_control_script_executor()`.
  // TODO(crbug.com/417307428): Remove the `document` parameter once
  // `features::kAutofillRequireSameDocument` is cleaned up.
  std::optional<FormData> ExtractFormData(blink::WebDocument document,
                                          FormRendererId form_id,
                                          CallTimerState::CallSite call_site);

 protected:
  // blink::WebAutofillClient:

  // Signals from blink that a form related element changed dynamically,
  // passing the type of the change, the element's FormControlTypeForAutofill()
  // if it is a form control, and a getter for the changed element.
  // TODO(crbug.com/40281981): Fire the signal for elements that become hidden.
  void DidChangeFormRelatedElementDynamically(
      blink::WebFormRelatedChangeType,
      std::optional<blink::mojom::FormControlType> form_control_type,
      base::FunctionRef<blink::WebElement()> element) override;

  // content::RenderFrameObserver:

  void DidCommitProvisionalLoad(ui::PageTransition transition) override;
  void DidCreateDocumentElement() override;
  void DidDispatchDOMContentLoadedEvent() override;
  void DidChangeScrollOffset(blink::mojom::ScrollType) override;
  void AccessibilityModeChanged(const ui::AXMode& mode) override;
  void OnDestruct() override;

  // This function fires `FocusOnFormField()` xor `FocusOnNonFormField()`:
  // - It calls `FocusOnFormField()` iff the newly focused element is a non-null
  //   `WebFormControlElement` or a non-null contenteditable whose `FormData`
  //   can be extracted.
  // - It calls `FocusOnNonFormField()` iff it does not call
  //   `FocusOnFormField()`.
  // See crbug.com/337690061 for details.
  void FocusedElementChanged(
      const blink::WebElement& new_focused_element) override;

 private:
  class DeferringAutofillDriver;
  friend class AutofillAgentTestApi;
  // Use unsafe_render_frame() instead.
  template <typename T = int>
  content::RenderFrame* render_frame(T* = 0) const {
    static_assert(
        std::is_void_v<T>,
        "Beware that the RenderFrame may become nullptr by OnDestruct() "
        "because AutofillAgent destructs itself asynchronously. Use "
        "unsafe_render_frame() instead and test that it is non-nullptr.");
  }

  // To be called when all forms are irretrievably gone, e.g., when a new
  // document is loaded.
  void Reset();

  // blink::WebAutofillClient:
  void TextFieldCleared(const blink::WebFormControlElement&) override;
  void TextFieldDidEndEditing(const blink::WebInputElement& element) override;
  void TextFieldValueChanged(
      const blink::WebFormControlElement& element) override;
  void ContentEditableDidChange(const blink::WebElement& element) override;
  void TextFieldDidReceiveKeyDown(
      const blink::WebInputElement& input_element,
      const blink::WebKeyboardEvent& event) override;
  void OpenTextDataListChooser(const blink::WebInputElement& element) override;
  void DataListOptionsChanged(const blink::WebInputElement& element) override;
  void UserGestureObserved() override;
  void AjaxSucceeded() override;
  void JavaScriptSetValue(blink::WebFormControlElement element,
                          const blink::WebString& old_value,
                          bool was_autofilled,
                          bool value_changed) override;
  void DidCompleteFocusChangeInFrame() override;
  void DidReceiveLeftMouseDownOrGestureTapInNode(
      const blink::WebNode& node) override;
  void DidReceiveLeftPointerDownBeforeDispatch(
      const blink::WebNode& target_node) override;
  void SelectFieldOptionsChanged(
      const blink::WebFormControlElement& element) override;
  void SelectControlSelectionChanged(
      const blink::WebFormControlElement& element) override;
  void FormElementReset(const blink::WebFormElement& form) override;
  void PasswordFieldReset(const blink::WebInputElement& element) override;
  bool IsAutofillableElement(
      const blink::WebFormControlElement& element) const override;
  void OnDevToolsSessionConnectionChanged(bool attached) override;
  void EmitFormIssuesToDevtools() override;

  // Starts observing the caret in the given element. Previous observers are
  // implicitly deleted. The event handler is HandleCaretMovedInFormField().
  void ObserveCaret(blink::WebElement element);

  // Calls CaretMovedInFormField() in a throttled manner.
  //
  // If HandleCaretMovedInFormField() has been called in the past 100 ms,
  // CaretMovedInFormField() is (re-)scheduled to be fired in 100 ms. Otherwise,
  // it is fired synchronously.
  //
  // Thus, the first event is fired immediately, but fast successive events are
  // throttled until no event has been fired for 200 ms.
  void HandleCaretMovedInFormField(blink::WebElement element,
                                   blink::WebDOMEvent event);

  void HandleFocusChangeComplete(bool focused_node_was_last_clicked,
                                 const SynchronousFormCache& form_cache);

  // Hides any currently visible popup, clears the preview, and (if
  // `!config_.focus_requires_scroll`) notifies the driver of the scroll.
  // Called asynchronously to prevent reentrancy issues with Blink
  // (see crbug.com/40559425 and crbug.com/589800520).
  void HidePopupOnScroll();

  // Returns if a call to `AskForValuesToFill()` should be skipped.
  // Rate limits exist per field and per frame. See the function
  // body for further details.
  bool ShouldThrottleAskForValuesToFill(
      FieldRendererId field,
      AutofillSuggestionTriggerSource trigger_source);
  void ResetTokenBucket();

  // Set `element` to display the given `value`.
  void DoFillFieldWithValue(std::u16string_view value,
                            blink::WebFormControlElement& element,
                            blink::WebAutofillState autofill_state);

  // Notifies the AutofillDriver in the browser process of new and/or removed
  // forms, modulo throttling.
  //
  // Throttling means that the actual work -- that is, extracting the forms and
  // invoking AutofillDriver::FormsSeen() -- is delayed by (at least) 100 ms.
  // All subsequent calls within the next (at least) 100 ms return early.
  //
  // Calls `callback(true)` asynchronously after the timer is completed.
  // Otherwise, calls `callback(false)` immediately.
  void ExtractForms(FrameBoundOneShotTimer& timer,
                    base::OnceCallback<void(bool)> callback);

  // This function can be implemented through the one above, but it exists to
  // avoid memory allocation for the OnceCallback state. Allocation and
  // destruction of this callback in the hot path (when timer is already
  // running) is expensive.
  // Called when `element` is added/reassociated dynamically in the DOM.
  void ExtractFormsAndNotifyPasswordAutofillAgent(
      FrameBoundOneShotTimer& timer,
      const blink::WebElement& element);

  void ExtractFormsUnthrottled(base::OnceCallback<void(bool)> callback,
                               const CallTimerState& timer_state);

  // Wrapper around `form_util::FindFormAndFieldForFormControlElement()`.
  std::optional<form_util::FormAndField> FindFormAndFieldForFormControlElement(
      const blink::WebFormControlElement& element,
      CallTimerState::CallSite call_site,
      base::optional_ref<const SynchronousFormCache> form_cache);

  // Extracts custom form controls in the current document and returns those
  // belonging to `form_id` (or the unowned form if `form_id.is_null()`).
  // TODO(crbug.com/417307428): Remove the `document` parameter once
  // `features::kAutofillRequireSameDocument` is cleaned up.
  std::vector<CustomFormControl> ExtractCustomFormControlsForForm(
      blink::WebDocument document,
      FormRendererId form_id);

  // Must be called whenever the browser may have displayed Autofill
  // suggestions.
  void OnMaybeMadeSuggestionsVisible();

  // Hides any currently showing Autofill popup.
  void HidePopup();

  gfx::Rect GetCaretBounds() const;

  // Stops all timers owned by `AutofillAgent`.
  void StopTimers();

  // Helpers for SelectFieldOptionsChanged() and
  // DataListOptionsChanged(), which get called after a timer that is restarted
  // when another event of the same type started.
  void BatchSelectOptionChange(FieldRendererId element_id);
  void BatchDataListOptionChange(FieldRendererId element_id);

#if !BUILDFLAG(IS_ANDROID)
  // Called when a custom JavaScript autofill is detected by
  // `JavaScriptAutofillTracker`.
  void OnJavaScriptAutofillDetected(
      blink::WebFormControlElement trigger_field,
      std::vector<mojom::JavaScriptFieldModificationPtr> field_modifications,
      base::TimeTicks detection_start_timestamp);
#endif

  // Stores immutable configuration this agent was created with. It contains
  // features and settings that are specific to the client using this agent.
  const Config config_;

  // Contains the forms of the document.
  FormCache form_cache_{this};

  std::unique_ptr<PasswordAutofillAgent> password_autofill_agent_;
  std::unique_ptr<PasswordGenerationAgent> password_generation_agent_;

  // The element corresponding to the last request sent for form field Autofill.
  FieldRendererId last_queried_element_id_;

  // List of elements that are currently being previewed, along with their
  // autofill state before the preview.
  std::vector<std::pair<FieldRendererId, blink::WebAutofillState>>
      previewed_elements_;

  class {
   public:
    // Whether the Autofill popup is possibly visible. This serves two purposes:
    // - As a performance improvement so that the browser process isn't flooded
    //   with HidePopup() calls when no popup is visible.
    // - Cancel pending HidePopup() triggered asynchronously by
    //   DidChangeScrollOffset().
    //
    // It is not fully reliable though because the browser may effectively
    // process AskForValuesToFill() and HidePopup() in the wrong order. See
    // crbug.com/595576258.
    bool is_maybe_visible() const { return maybe_visible_; }
    void Reset() { *this = {}; }

   private:
    friend void AutofillAgent::OnMaybeMadeSuggestionsVisible();
    bool maybe_visible_ = false;
  } popup_state_;

  bool last_left_mouse_down_or_gesture_tap_in_node_caused_focus_ = false;

  // This is never null, it is created at construction time and is not changed
  // until destruction time.
  std::unique_ptr<FormSubmissionTracker> form_tracker_;

  mojo::AssociatedReceiver<mojom::AutofillAgent> receiver_{this};

  // Runs the custom form control script of the current document, which the
  // browser loads through it. Only exists if custom form control scripts are
  // enabled (see `EnableCustomFormControlScripts()`).
  std::unique_ptr<CustomFormControlAgent> custom_form_control_agent_;

  mojo::AssociatedRemote<mojom::AutofillDriver> autofill_driver_;

  // For deferring messages to the browser process while prerendering.
  std::unique_ptr<DeferringAutofillDriver> deferring_autofill_driver_;

  // A list of pending refill operations and their associated callbacks created
  // by RequestRefill(). Automatically calls the callbacks when the refill is
  // fulfilled or rejected.
  //
  // A refill is *fulfilled* if there's an ApplyFormAction() reply to the
  // outgoing RequestRefill().
  //
  // A refill is *rejected* if ApplyFormAction() is not called within a timeout
  // (`kRequestRefillTimeout`).
  //
  // A refill is *pending* if it is neither fulfilled nor rejected.
  class PendingRefillList {
   public:
    PendingRefillList();
    PendingRefillList(const PendingRefillList&) = delete;
    PendingRefillList& operator=(const PendingRefillList&) = delete;
    ~PendingRefillList();

    void Add(const FillId& fill_id,
             base::OnceCallback<void(bool)> callback,
             content::RenderFrame& render_frame);

    void Fulfill(const FillId& fill_id) {
      RunAndRemove(fill_id, /*fulfilled=*/true);
    }

    void Reject(const FillId& fill_id) {
      RunAndRemove(fill_id, /*fulfilled=*/false);
    }

   private:
    struct Refill;

    void RunAndRemove(const FillId& fill_id, bool fulfilled);

    std::list<Refill> list_;
  } pending_refills_;

  bool was_last_action_fill_ = false;

  // Timers for throttling handling of frequent events.
  std::map<FieldRendererId, FrameBoundOneShotTimer>
      select_option_change_batch_timer_;
  FrameBoundOneShotTimer datalist_option_change_batch_timer_{
      *unsafe_render_frame(), blink::TaskType::kInternalAutofill};
  // TODO(crbug.com/40267764): Merge some or all of these timers?
  FrameBoundOneShotTimer process_forms_after_dynamic_change_timer_{
      *unsafe_render_frame(), blink::TaskType::kInternalAutofill};
  FrameBoundOneShotTimer process_forms_form_extraction_timer_{
      *unsafe_render_frame(), blink::TaskType::kInternalAutofill};
  FrameBoundOneShotTimer process_forms_form_extraction_with_response_timer_{
      *unsafe_render_frame(), blink::TaskType::kInternalAutofill};
  FrameBoundOneShotTimer hide_popup_on_scroll_timer_{
      *unsafe_render_frame(), blink::TaskType::kInternalUserInteraction};

  // True iff DidDispatchDOMContentLoadedEvent() fired since the last
  // navigation.
  bool is_dom_content_loaded_ = false;

  // Will be set when accessibility mode changes, depending on what the new mode
  // is.
  bool is_screen_reader_enabled_ = false;

  // Map WebFormControlElement to the pair of:
  // 1) The most recent text that user typed or autofilled in input elements.
  // Used for storing credit card number/username/password before JavaScript
  // changes them.
  // 2) Field properties mask, i.e. whether the field was autofilled, modified
  // by user, etc. (see FieldPropertiesMask).
  scoped_refptr<FieldDataManager> field_data_manager_ =
      base::MakeRefCounted<FieldDataManager>();

  // Stores the mapping from a form element's ID to results of button titles
  // heuristics for that form.
  form_util::ButtonTitlesCache button_titles_cache_;

  // State for ObserveCaret() and HandleCaretMovedInFormField().
  // See those functions for details.
  struct Caret {
   public:
    explicit Caret(content::RenderFrame& render_frame);

   private:
    friend void AutofillAgent::StopTimers();
    friend void AutofillAgent::ObserveCaret(blink::WebElement element);
    friend void AutofillAgent::HandleCaretMovedInFormField(
        blink::WebElement element,
        blink::WebDOMEvent event);
    // Removes the caret listener for the currently observed WebElement (if
    // any).
    base::ScopedClosureRunner remove_listener;
    // The last time a CaretMovedInFormField().
    base::Time time_of_last_event;
    // The timer for the next mojom::AutofillDriver::CaretMovedInFormField().
    FrameBoundOneShotTimer timer;
  } caret_state_{*unsafe_render_frame()};

  struct {
    base::TimeTicks last_autofill_agent_reset = base::TimeTicks::Now();
    base::TimeTicks last_dom_content_loaded;
  } timing_;

  struct {
    base::TimeTicks time;
    FieldRendererId field = {};
  } last_ask_for_values_to_fill_;

  struct {
    // Remaining tokens. Calls to AskForValuesToFill() are only permitted
    // while tokens remain. Each call consumes a token. Tokens are replenished
    // at a capped rate.
    int tokens = 0;
    base::TimeTicks last_replenish_time;
  } ask_for_values_to_fill_throttle_;

  struct {
    bool has_warned = false;
    std::vector<base::ScopedClosureRunner> remove_listeners;
  } input_warnings_;

  const bool replace_form_element_observer_ = false;

  EmailVerificationHandler email_verification_handler_;

#if !BUILDFLAG(IS_ANDROID)
  // Tracks when an autofill operation is performed on a form via JavaScript,
  // and not via regular Chrome Autofill.
  JavaScriptAutofillTracker javascript_autofill_tracker_;
#endif

  base::ScopedClosureRunner form_element_intersection_observer_;

  base::WeakPtrFactory<AutofillAgent> weak_ptr_factory_{this};
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CONTENT_RENDERER_AUTOFILL_AGENT_H_
