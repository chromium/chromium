// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/content/renderer/password_generation_agent.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/command_line.h"
#include "base/containers/map_util.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "components/autofill/content/renderer/form_autofill_util.h"
#include "components/autofill/content/renderer/password_autofill_agent.h"
#include "components/autofill/content/renderer/password_form_conversion_util.h"
#include "components/autofill/content/renderer/synchronous_form_cache.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_switches.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/password_form_generation_data.h"
#include "components/autofill/core/common/password_generation_util.h"
#include "components/autofill/core/common/signatures.h"
#include "content/public/renderer/render_frame.h"
#include "google_apis/gaia/gaia_urls.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/scroll/scroll_enums.mojom-shared.h"
#include "third_party/blink/public/platform/web_security_origin.h"
#include "third_party/blink/public/web/web_autofill_state.h"
#include "third_party/blink/public/web/web_document.h"
#include "third_party/blink/public/web/web_form_control_element.h"
#include "third_party/blink/public/web/web_form_element.h"
#include "third_party/blink/public/web/web_input_element.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_view.h"
#include "ui/gfx/geometry/rect.h"

using blink::WebAutofillState;
using blink::WebDocument;
using blink::WebFormControlElement;
using blink::WebFormElement;
using blink::WebInputElement;
using blink::WebLocalFrame;

using enum blink::mojom::FormControlType;

namespace autofill {

namespace {

using ::autofill::form_util::GetTextDirectionForElement;
using Logger = ::autofill::SavePasswordProgressLogger;

// Returns the renderer id of the next password field in |control_elements|
// after |new_password|. This field is likely to be the confirmation field.
// Returns a null renderer ID if there is no such field.
FieldRendererId FindConfirmationPasswordFieldId(
    const std::vector<WebFormControlElement>& control_elements,
    const WebFormControlElement& new_password) {
  auto iter = std::ranges::find(control_elements, new_password);

  if (iter == control_elements.end())
    return FieldRendererId();

  ++iter;
  for (; iter != control_elements.end(); ++iter) {
    const WebInputElement input_element = iter->DynamicTo<WebInputElement>();
    if (input_element &&
        input_element.FormControlTypeForAutofill() == kInputPassword) {
      return form_util::GetFieldRendererId(input_element);
    }
  }
  return FieldRendererId();
}

WebInputElement GetInputByRendererId(const WebDocument& document,
                                     FieldRendererId field_id) {
  return form_util::GetFormControlByRendererId(document, field_id)
      .DynamicTo<WebInputElement>();
}

void PreviewGeneratedValue(WebInputElement& input_element,
                           const blink::WebString& value) {
  input_element.SetShouldRevealPassword(true);
  input_element.SetSuggestedValue(value);
}

void ClearPreviewedValue(WebInputElement& input_element) {
  input_element.SetShouldRevealPassword(false);
  input_element.SetSuggestedValue(blink::WebString());
}

// Mirrors the value of `element` to all other `elements` and updates their
// autofill state to `Autofilled`.
void CopyElementValueToOtherInputElements(
    const blink::WebInputElement& element,
    base::span<blink::WebInputElement> elements,
    SynchronousFormCache& form_cache) {
  // `SetAutofillValue()` and `SetAutofillState()` called below dispatch
  // synchronous events that may modify the DOM or invalidate cached forms.
  form_cache.Invalidate();
  for (blink::WebInputElement& e : elements) {
    if (element != e) {
      e.SetAutofillValue(element.Value(), blink::WebAutofillState::kAutofilled,
                         blink::IsSensitiveAutofillValue(true));
    }
    e.SetAutofillState(blink::WebAutofillState::kAutofilled);
  }
}

}  // namespace

// During prerendering, we do not want the renderer to send messages to the
// corresponding driver. Since we use a channel associated interface, we still
// need to set up the mojo connection as before (i.e., we can't defer binding
// the interface). Instead, we enqueue our messages here as post-activation
// tasks. See post-prerendering activation steps here:
// https://wicg.github.io/nav-speculation/prerendering.html#prerendering-bcs-subsection
class PasswordGenerationAgent::DeferringPasswordGenerationDriver
    : public mojom::PasswordGenerationDriver {
 public:
  explicit DeferringPasswordGenerationDriver(PasswordGenerationAgent* agent)
      : agent_(agent) {}
  ~DeferringPasswordGenerationDriver() override = default;

 private:
  template <typename F, typename... Args>
  void SendMsg(F fn, Args&&... args) {
    if (auto* driver = agent_->unsafe_driver()) {
      DCHECK(!agent_->IsPrerendering());
      DCHECK_NE(driver, this);
      (driver->*fn)(std::forward<Args>(args)...);
    }
  }
  template <typename F, typename... Args>
  void DeferMsg(F fn, Args... args) {
    if (auto* render_frame = agent_->unsafe_render_frame()) {
      DCHECK(agent_->IsPrerendering());
      render_frame->GetWebFrame()
          ->GetDocument()
          .AddPostPrerenderingActivationStep(base::BindOnce(
              &DeferringPasswordGenerationDriver::SendMsg<F, Args...>,
              weak_ptr_factory_.GetWeakPtr(), fn, std::forward<Args>(args)...));
    }
  }
  void AutomaticGenerationAvailable(
      const password_generation::PasswordGenerationUIData&
          password_generation_ui_data) override {
    DeferMsg(&mojom::PasswordGenerationDriver::AutomaticGenerationAvailable,
             password_generation_ui_data);
  }
  void PresaveGeneratedPassword(const FormData& form_data,
                                const std::u16string& password_value) override {
    DeferMsg(&mojom::PasswordGenerationDriver::PresaveGeneratedPassword,
             form_data, password_value);
  }
  void PasswordNoLongerGenerated(const FormData& form_data) override {
    DeferMsg(&mojom::PasswordGenerationDriver::PasswordNoLongerGenerated,
             form_data);
  }
#if !BUILDFLAG(IS_ANDROID)
  void ShowPasswordEditingPopup(const gfx::RectF& bounds,
                                const FormData& form_data,
                                FieldRendererId field_renderer_id,
                                const std::u16string& password_value) override {
    DeferMsg(&mojom::PasswordGenerationDriver::ShowPasswordEditingPopup, bounds,
             form_data, field_renderer_id, password_value);
  }
  void PasswordGenerationRejectedByTyping() override {
    DeferMsg(
        &mojom::PasswordGenerationDriver::PasswordGenerationRejectedByTyping);
  }
  void FrameWasScrolled() override {
    DeferMsg(&mojom::PasswordGenerationDriver::FrameWasScrolled);
  }
  void GenerationElementLostFocus() override {
    DeferMsg(&mojom::PasswordGenerationDriver::GenerationElementLostFocus);
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  raw_ptr<PasswordGenerationAgent> agent_ = nullptr;
  base::WeakPtrFactory<DeferringPasswordGenerationDriver> weak_ptr_factory_{
      this};
};

// Contains information about generation status for an element for the
// lifetime of the possible interaction.
struct PasswordGenerationAgent::GenerationItemInfo {
  GenerationItemInfo(WebInputElement generation_element,
                     FormData form_data,
                     std::vector<WebInputElement> password_elements)
      : generation_element_id(
            form_util::GetFieldRendererId(generation_element)),
        form_data(std::move(form_data)),
        password_element_ids(
            base::ToVector(password_elements,
                           [](const WebInputElement& element) {
                             return form_util::GetFieldRendererId(element);
                           })),
        generation_element_for_kill_switch(
            base::FeatureList::IsEnabled(
                features::kAutofillUseFieldRendererIdsInPasswordGeneration)
                ? WebInputElement()
                : std::move(generation_element)),
        password_elements_for_kill_switch(
            base::FeatureList::IsEnabled(
                features::kAutofillUseFieldRendererIdsInPasswordGeneration)
                ? std::vector<WebInputElement>()
                : std::move(password_elements)) {}

  GenerationItemInfo(const GenerationItemInfo&) = delete;
  GenerationItemInfo& operator=(const GenerationItemInfo&) = delete;

  ~GenerationItemInfo() = default;

  // Returns the element where we want to trigger password generation UI.
  // May be null.
  WebInputElement GetGenerationElement(const WebDocument& document) const {
    if (!base::FeatureList::IsEnabled(
            features::kAutofillUseFieldRendererIdsInPasswordGeneration)) {
      return generation_element_for_kill_switch;
    }
    return GetInputByRendererId(document, generation_element_id);
  }

  // Returns the password elements (new password only or both new password and
  // confirmation password) in the form.
  std::vector<WebInputElement> GetPasswordElements(
      const WebDocument& document) const {
    if (!base::FeatureList::IsEnabled(
            features::kAutofillUseFieldRendererIdsInPasswordGeneration)) {
      return password_elements_for_kill_switch;
    }
    std::vector<WebInputElement> elements;
    for (FieldRendererId id : password_element_ids) {
      if (WebInputElement element = GetInputByRendererId(document, id)) {
        elements.push_back(element);
      }
    }
    return elements;
  }

  // Returns true iff `element` is the generation element.
  bool IsGenerationElement(const WebInputElement& element) const {
    if (!base::FeatureList::IsEnabled(
            features::kAutofillUseFieldRendererIdsInPasswordGeneration)) {
      return element && generation_element_for_kill_switch == element;
    }
    return element &&
           generation_element_id == form_util::GetFieldRendererId(element);
  }

  // Element where we want to trigger password generation UI.
  FieldRendererId generation_element_id;

  // FormData for the generation element.
  FormData form_data;

  // Password elements (new password only or both new password and
  // confirmation password) in the form.
  std::vector<FieldRendererId> password_element_ids;

  // If the password field at `generation_element_id` contains a generated
  // password.
  bool password_is_generated = false;

  // True if the last password generation was manually triggered.
  bool is_manually_triggered = false;

  // True if a password was generated and the user edited it. Used for UMA
  // stats.
  bool password_edited = false;

  // True if the user was editing a generated password, left that state by
  // removing below `kMinimumLengthForEditedPassword` characters, but did not
  // change focus or delete the password fully (in that case the field should
  // remain revealed).
  bool password_revealed_after_editing = false;

  // True if the generation popup was shown during this navigation. Used to
  // track UMA stats per page visit rather than per display, since the former
  // is more interesting.
  // TODO(crbug.com/40577440): Remove this or change the description of the
  // logged event as calling AutomaticgenerationStatusChanged will no longer
  // imply that a popup is shown. This could instead be logged with the
  // metrics collected on the browser process.
  bool generation_popup_shown = false;

  // True if the editing popup was shown during this navigation. Used to track
  // UMA stats per page rather than per display, since the former is more
  // interesting.
  bool editing_popup_shown = false;

  // True when PasswordGenerationAgent updates other password fields on the page
  // due to the generated password being edited. It's used to suppress the fake
  // blur events coming from there.
  bool updating_other_password_fields = false;

  // True if the user explicitly rejected the generation by clicking the cancel
  // button. In this case, the generation popup should not be shown again in
  // this navigation unless explicitly triggered from the context menu.
  bool generation_rejected = false;

 private:
  // Empty when `kAutofillUseFieldRendererIdsInPasswordGeneration` is enabled.
  WebInputElement generation_element_for_kill_switch;
  std::vector<WebInputElement> password_elements_for_kill_switch;
};

PasswordGenerationAgent::PasswordGenerationAgent(
    content::RenderFrame* render_frame,
    PasswordAutofillAgent* password_agent,
    blink::AssociatedInterfaceRegistry* registry)
    : content::RenderFrameObserver(render_frame),
      mark_generation_element_(
          base::CommandLine::ForCurrentProcess()->HasSwitch(
              switches::kShowAutofillSignatures)),
      password_agent_(password_agent) {
  registry->AddInterface<mojom::PasswordGenerationAgent>(base::BindRepeating(
      &PasswordGenerationAgent::BindPendingReceiver, base::Unretained(this)));
  password_agent_->SetPasswordGenerationAgent(this);
}

PasswordGenerationAgent::~PasswordGenerationAgent() {
  // Reset the pointer to `this` to avoid its dangling.
  password_agent_->SetPasswordGenerationAgent(nullptr);
}

void PasswordGenerationAgent::BindPendingReceiver(
    mojo::PendingAssociatedReceiver<mojom::PasswordGenerationAgent>
        pending_receiver) {
  receiver_.Bind(std::move(pending_receiver));
}

void PasswordGenerationAgent::DidCommitProvisionalLoad(
    ui::PageTransition transition) {
  // Update stats for primary main frame navigation.
  if (auto* frame = unsafe_render_frame();
      frame && frame->GetWebFrame()->IsOutermostMainFrame()) {
    auto [item, auto_protect] = current_generation_item_.GetAndProtect();
    if (item) {
      if (item->password_edited) {
        password_generation::LogPasswordGenerationEvent(
            password_generation::PASSWORD_EDITED);
      }
      if (item->generation_popup_shown) {
        password_generation::LogPasswordGenerationEvent(
            password_generation::GENERATION_POPUP_SHOWN);
      }
      if (item->editing_popup_shown) {
        password_generation::LogPasswordGenerationEvent(
            password_generation::EDITING_POPUP_SHOWN);
      }
    }
  }

  // Safe because DidCommitProvisionalLoad() is not called reentrantly.
  current_generation_item_.CheckedSet(nullptr);
  generation_enabled_fields_.clear();
}

void PasswordGenerationAgent::DidChangeScrollOffset(blink::mojom::ScrollType) {
#if !BUILDFLAG(IS_ANDROID)
  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  auto* driver = unsafe_driver();
  if (!driver || !item) {
    return;
  }
  driver->FrameWasScrolled();
#endif  // !BUILDFLAG(IS_ANDROID)
}

void PasswordGenerationAgent::OnDestruct() {
  receiver_.reset();
}

void PasswordGenerationAgent::OnFieldAutofilled(
    const WebInputElement& password_element) {
  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  if (item && item->password_is_generated &&
      item->IsGenerationElement(password_element)) {
    password_generation::LogPasswordGenerationEvent(
        password_generation::PASSWORD_DELETED_BY_AUTOFILLING);
    PasswordNoLongerGenerated(/*form_cache=*/std::nullopt);
    if (WebInputElement generation_element =
            item->GetGenerationElement(GetDocument())) {
      generation_element.SetShouldRevealPassword(false);
    }
  }
}

bool PasswordGenerationAgent::ShouldIgnoreBlur() {
  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  return item && item->updating_other_password_fields;
}

bool PasswordGenerationAgent::IsPrerendering() const {
  auto* frame = unsafe_render_frame();
  return frame && frame->GetWebFrame()->GetDocument().IsPrerendering();
}

void PasswordGenerationAgent::PreviewGenerationSuggestion(
    const std::u16string& password) {
  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  CHECK(item);

  for (WebInputElement& password_field :
       item->GetPasswordElements(GetDocument())) {
    PreviewGeneratedValue(password_field,
                          blink::WebString::FromUtf16(password));
  }
}

void PasswordGenerationAgent::ClearPreviewedForm() {
  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  if (!item) {
    return;
  }

  for (WebInputElement& password_field :
       item->GetPasswordElements(GetDocument())) {
    if (password_field.SuggestedValue().IsEmpty()) {
      continue;
    }
    ClearPreviewedValue(password_field);
  }
}

void PasswordGenerationAgent::GeneratedPasswordAccepted(
    const std::u16string& password) {
  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  // Check that the navigation in between didn't reset the state and that the
  // generation element is still accessible in the current document.
  if (!item || !item->GetGenerationElement(GetDocument())) {
    return;
  }
  CHECK(!password.empty());
  CHECK_LE(kMinimumLengthForEditedPassword, password.size());
  item->password_is_generated = true;
  item->password_edited = false;
  password_generation::LogPasswordGenerationEvent(
      password_generation::PASSWORD_ACCEPTED);
  LogMessage(Logger::STRING_GENERATION_RENDERER_GENERATED_PASSWORD_ACCEPTED);

  // Preview needs to be cleared before filling to be removed correctly.
  password_agent_->autofill_agent().ClearPreviewedForm();

  for (WebInputElement& password_element :
       item->GetPasswordElements(GetDocument())) {
    base::AutoReset<bool> auto_reset_update_confirmation_password(
        &item->updating_other_password_fields, true);
    password_element.SetAutofillValue(blink::WebString::FromUtf16(password),
                                      blink::WebAutofillState::kAutofilled,
                                      blink::IsSensitiveAutofillValue(true));
    // crbug.com/1467893: JS can clear the generated password. In this case
    // consider filling unsuccessful and don't presave the password.
    if (password_element.Value().IsEmpty()) {
      return;
    }
    password_agent_->TrackAutofilledElement(password_element);
  }
  CHECK(std::ranges::contains(item->password_element_ids,
                              item->generation_element_id));

  if (WebInputElement generation_element =
          item->GetGenerationElement(GetDocument())) {
    std::optional<FormData> presaved_form_data =
        CreateFormDataToPresave(generation_element, /*form_cache=*/{});
    const std::u16string generated_password =
        generation_element.Value().Utf16();
    if (auto* driver = unsafe_driver();
        driver && presaved_form_data && !generated_password.empty()) {
      driver->PresaveGeneratedPassword(*presaved_form_data, generated_password);
    }
  }

  // Call UpdateStateForTextChange after the corresponding PasswordFormManager
  // is notified that the password was generated.
  for (const WebInputElement& password_element :
       item->GetPasswordElements(GetDocument())) {
    // Needed to notify password_autofill_agent that the content of the field
    // has changed. Without this we will overwrite the generated
    // password with an Autofilled password when saving.
    // https://crbug.com/493455
    password_agent_->autofill_agent().UpdateStateForTextChange(
        password_element, FieldPropertiesFlags::kUserTyped, /*form_cache=*/{});
  }
}

void PasswordGenerationAgent::GeneratedPasswordRejected() {
  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  if (item) {
    item->generation_rejected = true;
  }
}

void PasswordGenerationAgent::FocusNextFieldAfterPasswords() {
  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  if (!item) {
    return;
  }

  for (const WebInputElement& password_element :
       item->GetPasswordElements(GetDocument())) {
    if (auto* frame = unsafe_render_frame();
        frame && password_element == password_agent_->last_queried_element()
                                         .DynamicTo<WebInputElement>()) {
      frame->GetWebView()->AdvanceFocus(false);
    }
  }
}

std::optional<FormData> PasswordGenerationAgent::CreateFormDataToPresave(
    WebInputElement generation_element,
    const SynchronousFormCache& form_cache) {
  CHECK(!generation_element.IsNull());
  // Since the form for pre-saving should match a form in the browser, create it
  // with the same algorithm (to match html attributes, action, etc.).
  return password_agent_->GetFormData(
      form_util::GetFormRendererId(
          generation_element.GetOwningFormForAutofill()),
      form_cache);
}

void PasswordGenerationAgent::FoundFormEligibleForGeneration(
    const PasswordFormGenerationData& form) {
  generation_enabled_fields_[form.new_password_renderer_id] = form;

  if (mark_generation_element_) {
    WebFormControlElement new_password_input =
        form_util::GetFormControlByRendererId(GetDocument(),
                                              form.new_password_renderer_id);
    if (new_password_input) {
      // Mark the input element with renderer id
      // |form.new_password_renderer_id|.
      new_password_input.SetAttribute("password_creation_field", "1");
    }
  }
}

void PasswordGenerationAgent::TriggeredGeneratePassword(
    TriggeredGeneratePasswordCallback callback) {
  if (!unsafe_render_frame() || !SetUpTriggeredGeneration()) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  WebInputElement generation_element =
      item->GetGenerationElement(GetDocument());
  if (!generation_element) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  LogMessage(Logger::STRING_GENERATION_RENDERER_SHOW_GENERATION_POPUP);
  // If the field is not |type=password|, the list of suggestions
  // should not be populated with passwords to avoid filling them in a
  // clear-text field.
  // `FormControlTypeForAutofill()` is deliberately not used.
  bool is_generation_element_password_type =
      generation_element.FormControlType()  // nocheck
      == kInputPassword;
  gfx::Rect bounds = generation_element.BoundsInWidget();
  if (content::RenderFrame* render_frame = unsafe_render_frame()) {
    bounds = render_frame->ConvertViewportToWindow(bounds);
  }
  password_generation::PasswordGenerationUIData password_generation_ui_data(
      gfx::RectF(bounds), generation_element.MaxLength(),
      generation_element.NameForAutofill().Utf16(), item->generation_element_id,
      is_generation_element_password_type,
      GetTextDirectionForElement(generation_element), item->form_data,
      item->generation_rejected);
  std::move(callback).Run(std::move(password_generation_ui_data));
  item->generation_popup_shown = true;
}

bool PasswordGenerationAgent::SetUpTriggeredGeneration() {
  const WebInputElement last_focused_password_element =
      password_agent_->last_queried_element().DynamicTo<WebInputElement>();
  if (!last_focused_password_element ||
      last_focused_password_element.IsReadOnly()) {
    return false;
  }

  FieldRendererId last_focused_password_element_id =
      form_util::GetFieldRendererId(last_focused_password_element);

  bool is_automatic_generation_available = false;
  if (const PasswordFormGenerationData* generation_data = base::FindOrNull(
          generation_enabled_fields_, last_focused_password_element_id)) {
    is_automatic_generation_available = true;
    MaybeCreateCurrentGenerationItem(
        last_focused_password_element,
        generation_data->confirmation_password_renderer_id, /*form_cache=*/{});
  } else {
    blink::WebDocument document = GetDocument();
    if (!document) {
      return false;
    }
    WebFormElement form =
        last_focused_password_element.GetOwningFormForAutofill();
    std::vector<WebFormControlElement> control_elements =
        form_util::GetOwnedAutofillableFormControls(document, form);

    MaybeCreateCurrentGenerationItem(
        last_focused_password_element,
        FindConfirmationPasswordFieldId(control_elements,
                                        last_focused_password_element),
        /*form_cache=*/{});
  }

  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  if (!item) {
    return false;
  }

  if (!item->IsGenerationElement(last_focused_password_element)) {
    return false;
  }

  item->is_manually_triggered = !is_automatic_generation_available;
  return true;
}

bool PasswordGenerationAgent::ShowPasswordGenerationSuggestions(
    const WebInputElement& element,
    const SynchronousFormCache& form_cache) {
  CHECK(element);

  if (const PasswordFormGenerationData* generation_data = base::FindOrNull(
          generation_enabled_fields_, form_util::GetFieldRendererId(element))) {
    MaybeCreateCurrentGenerationItem(
        element, generation_data->confirmation_password_renderer_id,
        form_cache);
  }

  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  if (!item || !item->IsGenerationElement(element)) {
    return false;
  }

  if (item->password_is_generated) {
    WebInputElement generation_element =
        item->GetGenerationElement(GetDocument());
    if (!generation_element) {
      return false;
    }
    size_t password_length = generation_element.Value().length();
    if (password_length < kMinimumLengthForEditedPassword) {
      // Password is too short to be considered generated.
      PasswordNoLongerGenerated(/*form_cache=*/std::nullopt);
      if (password_length == 0) {
        generation_element.SetShouldRevealPassword(false);
      }
      return MaybeOfferAutomaticGeneration();
    }
    generation_element.SetShouldRevealPassword(true);
#if !BUILDFLAG(IS_ANDROID)
    ShowEditingPopup(form_cache);
#endif  // !BUILDFLAG(IS_ANDROID)
    return true;
  }

  // Assume that if the password field has less than
  // |kMaximumCharsForGenerationOffer| characters then the user is not finished
  // typing their password and display the password suggestion.
  if (!element.IsReadOnly() && element.IsEnabled() &&
      element.Value().length() <= kMaximumCharsForGenerationOffer) {
    return MaybeOfferAutomaticGeneration();
  }

  return false;
}

void PasswordGenerationAgent::DidEndTextFieldEditing(
    const blink::WebInputElement& element) {
  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  if (item && item->IsGenerationElement(element)) {
#if !BUILDFLAG(IS_ANDROID)
    if (auto* driver = unsafe_driver()) {
      driver->GenerationElementLostFocus();
    }
#endif  // !BUILDFLAG(IS_ANDROID)
    item->password_revealed_after_editing = false;
    if (WebInputElement generation_element =
            item->GetGenerationElement(GetDocument())) {
      generation_element.SetShouldRevealPassword(false);
    }
  }
}

void PasswordGenerationAgent::TextFieldCleared(
    const blink::WebInputElement& element) {
  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  if (item && item->IsGenerationElement(element)) {
    if (item->password_is_generated) {
      PasswordNoLongerGenerated(/*form_cache=*/std::nullopt);
    }
    item->password_revealed_after_editing = false;
    if (WebInputElement generation_element =
            item->GetGenerationElement(GetDocument())) {
      generation_element.SetShouldRevealPassword(false);
    }
  }
}

bool PasswordGenerationAgent::TextDidChangeInTextField(
    const WebInputElement& element,
    SynchronousFormCache& form_cache) {
  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  if (!item || !item->IsGenerationElement(element)) {
    // Presave the username if it has been changed.
    if (item && item->password_is_generated && element) {
      WebInputElement generation_element =
          item->GetGenerationElement(GetDocument());
      if (generation_element &&
          element.GetOwningFormForAutofill() ==
              generation_element.GetOwningFormForAutofill()) {
        const std::u16string generated_password =
            generation_element.Value().Utf16();
        if (generated_password.empty()) {
          // JS cleared the generated password in the meantime. Consider the
          // user left the generation state.
          PasswordNoLongerGenerated(form_cache);
        } else {
          std::optional<FormData> presaved_form_data =
              CreateFormDataToPresave(generation_element, form_cache);
          if (auto* driver = unsafe_driver(); driver && presaved_form_data) {
            driver->PresaveGeneratedPassword(*presaved_form_data,
                                             generated_password);
          }
        }
      }
    }
    return false;
  }

  if (!item->password_is_generated) {
    if (element.Value().length() == 0) {
      MaybeOfferAutomaticGeneration();
    } else {
      // User has rejected the feature and has started typing a password.
#if !BUILDFLAG(IS_ANDROID)
      if (auto* driver = unsafe_driver()) {
        driver->PasswordGenerationRejectedByTyping();
      }
#endif  // !BUILDFLAG(IS_ANDROID)
      // If the user is still modifying the field after leaving the editing
      // state without fully clearing, it should remain revealed.
      if (WebInputElement generation_element =
              item->GetGenerationElement(GetDocument())) {
        generation_element.SetShouldRevealPassword(
            item->password_revealed_after_editing);
      }
    }
  } else {
    if (element.Value().length() < kMinimumLengthForEditedPassword) {
      // The call may pop up a generation prompt, replacing the editing prompt
      // if it was previously shown.
      MaybeOfferAutomaticGeneration();
      // Tell the browser that the state isn't "editing" anymore. The browser
      // should hide the editing prompt if it wasn't replaced above.
      item->password_revealed_after_editing = true;
      PasswordNoLongerGenerated(form_cache);
    } else {
      item->password_edited = true;
      base::AutoReset<bool> auto_reset_update_confirmation_password(
          &item->updating_other_password_fields, true);
      // Mirror edits to any confirmation password fields.
      std::vector<WebInputElement> password_elements =
          item->GetPasswordElements(GetDocument());
      CopyElementValueToOtherInputElements(element, password_elements,
                                           form_cache);
      if (WebInputElement generation_element =
              item->GetGenerationElement(GetDocument())) {
        std::optional<FormData> presaved_form_data =
            CreateFormDataToPresave(generation_element, form_cache);
        std::u16string generated_password = generation_element.Value().Utf16();
        if (auto* driver = unsafe_driver();
            driver && presaved_form_data && !generated_password.empty()) {
          driver->PresaveGeneratedPassword(*presaved_form_data,
                                           generated_password);
        }
      }
    }

    // Notify `password_agent_` of text changes to the other confirmation
    // password fields.
    for (const WebInputElement& password_element :
         item->GetPasswordElements(GetDocument())) {
      password_agent_->autofill_agent().UpdateStateForTextChange(
          password_element, FieldPropertiesFlags::kUserTyped, form_cache);
    }
  }
  return true;
}

bool PasswordGenerationAgent::MaybeOfferAutomaticGeneration() {
  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  // TODO(crbug.com/40580560): Add this check to the generation element class.
  if (item->is_manually_triggered) {
    return false;
  }
  AutomaticGenerationAvailable();
  return true;
}

void PasswordGenerationAgent::AutomaticGenerationAvailable() {
  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  CHECK(item);
  WebInputElement generation_element =
      item->GetGenerationElement(GetDocument());
  if (!generation_element) {
    return;
  }

  LogMessage(Logger::STRING_GENERATION_RENDERER_AUTOMATIC_GENERATION_AVAILABLE);
  // If the field is not |type=password|, the list of suggestions
  // should not be populated with passwordS to avoid filling them in a
  // clear-text field.
  // `FormControlTypeForAutofill()` is deliberately not used.
  bool is_generation_element_password_type =
      generation_element.FormControlType()  // nocheck
      == kInputPassword;
  gfx::Rect bounds = generation_element.BoundsInWidget();
  if (content::RenderFrame* render_frame = unsafe_render_frame()) {
    bounds = render_frame->ConvertViewportToWindow(bounds);
  }
  if (!unsafe_driver()) {
    return;
  }
  password_generation::PasswordGenerationUIData password_generation_ui_data(
      gfx::RectF(bounds), generation_element.MaxLength(),
      generation_element.NameForAutofill().Utf16(), item->generation_element_id,
      is_generation_element_password_type,
      GetTextDirectionForElement(generation_element), item->form_data,
      item->generation_rejected);
  item->generation_popup_shown = true;
  unsafe_driver()->AutomaticGenerationAvailable(password_generation_ui_data);
}

#if !BUILDFLAG(IS_ANDROID)
void PasswordGenerationAgent::ShowEditingPopup(
    const SynchronousFormCache& form_cache) {
  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  WebInputElement generation_element =
      item->GetGenerationElement(GetDocument());
  if (!generation_element) {
    return;
  }

  gfx::Rect bounds = generation_element.BoundsInWidget();
  if (content::RenderFrame* render_frame = unsafe_render_frame()) {
    bounds = render_frame->ConvertViewportToWindow(bounds);
  }
  gfx::RectF bounding_box(bounds);

  std::optional<FormData> form_data =
      CreateFormDataToPresave(generation_element, form_cache);
  if (!form_data) {
    return;
  }

  std::u16string password_value = generation_element.Value().Utf16();

  if (auto* driver = unsafe_driver()) {
    driver->ShowPasswordEditingPopup(
        bounding_box, *form_data, item->generation_element_id, password_value);
  }
  item->editing_popup_shown = true;
}
#endif  // !BUILDFLAG(IS_ANDROID)

void PasswordGenerationAgent::PasswordNoLongerGenerated(
    base::optional_ref<SynchronousFormCache> form_cache) {
  // `SetAutofillValue()` and `SetAutofillState()` called below dispatch
  // synchronous events that may modify the DOM or invalidate cached forms.
  if (form_cache) {
    form_cache->Invalidate();
  }
  auto [item, auto_protect] = current_generation_item_.GetAndProtect();
  DCHECK(item);
  DCHECK(item->password_is_generated);
  // Do not treat the password as generated, either here or in the browser.
  item->password_is_generated = false;
  item->password_edited = false;

  for (WebInputElement& password : item->GetPasswordElements(GetDocument())) {
    password.SetAutofillState(WebAutofillState::kNotFilled);
  }
  password_generation::LogPasswordGenerationEvent(
      password_generation::PASSWORD_DELETED);

  // Clear all other password fields.
  for (WebInputElement& element : item->GetPasswordElements(GetDocument())) {
    base::AutoReset<bool> auto_reset_update_confirmation_password(
        &item->updating_other_password_fields, true);
    if (!item->IsGenerationElement(element)) {
      element.SetAutofillValue(blink::WebString());
    }
  }

  if (WebInputElement generation_element =
          item->GetGenerationElement(GetDocument())) {
    std::optional<FormData> presaved_form_data =
        CreateFormDataToPresave(generation_element, /*form_cache=*/{});
    if (auto* driver = unsafe_driver(); driver && presaved_form_data) {
      driver->PasswordNoLongerGenerated(*presaved_form_data);
    }
  }
}

void PasswordGenerationAgent::MaybeCreateCurrentGenerationItem(
    WebInputElement generation_element,
    FieldRendererId confirmation_password_renderer_id,
    const SynchronousFormCache& form_cache) {
  std::optional<FormData> form_data;
  std::vector<WebInputElement> passwords;

  {
    auto [item, auto_protect] = current_generation_item_.GetAndProtect();
    // Do not create `current_generation_item_` if it already is created for
    // |generation_element| or the user accepted generated password. So if the
    // user accepted the generated password, generation is not offered on any
    // other field.
    if (item && (item->IsGenerationElement(generation_element) ||
                 item->password_is_generated)) {
      return;
    }

    form_data = password_agent_->GetFormData(
        form_util::GetFormRendererId(
            generation_element.GetOwningFormForAutofill()),
        form_cache);

    if (!form_data) {
      return;
    }

    passwords = {generation_element};

    if (WebInputElement confirmation_password = GetInputByRendererId(
            GetDocument(), confirmation_password_renderer_id)) {
      passwords.push_back(confirmation_password);
    }
  }

  if (current_generation_item_.IsProtected()) {
    return;  // May happen due to reentrant calls (caused by JS handlers).
  }
  current_generation_item_.CheckedSet(std::make_unique<GenerationItemInfo>(
      generation_element, std::move(*form_data), std::move(passwords)));

  generation_element.MaybeSetHasBeenPasswordField();

  generation_element.SetAttribute("aria-autocomplete", "list");
}

mojom::PasswordGenerationDriver* PasswordGenerationAgent::unsafe_driver() {
  if (IsPrerendering()) {
    if (!deferring_password_generation_driver_) {
      deferring_password_generation_driver_ =
          std::make_unique<DeferringPasswordGenerationDriver>(this);
    }
    return deferring_password_generation_driver_.get();
  }

  // Lazily bind this interface.
  if (auto* frame = unsafe_render_frame();
      frame && !password_generation_client_) {
    frame->GetRemoteAssociatedInterfaces()->GetInterface(
        &password_generation_client_);
  }

  return password_generation_client_.get();
}

WebDocument PasswordGenerationAgent::GetDocument() const {
  return unsafe_render_frame() && unsafe_render_frame()->GetWebFrame()
             ? unsafe_render_frame()->GetWebFrame()->GetDocument()
             : WebDocument();
}

void PasswordGenerationAgent::LogMessage(Logger::StringID message_id) {
  if (!password_agent_->logging_state_active() ||
      !password_agent_->unsafe_driver()) {
    return;
  }
  RendererSavePasswordProgressLogger logger(password_agent_->unsafe_driver());
  logger.LogMessage(message_id);
}

void PasswordGenerationAgent::LogBoolean(Logger::StringID message_id,
                                         bool truth_value) {
  if (!password_agent_->logging_state_active() ||
      !password_agent_->unsafe_driver()) {
    return;
  }
  RendererSavePasswordProgressLogger logger(password_agent_->unsafe_driver());
  logger.LogBoolean(message_id, truth_value);
}

}  // namespace autofill
