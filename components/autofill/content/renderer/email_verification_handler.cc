// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/content/renderer/email_verification_handler.h"

#include <optional>
#include <string>

#include "base/feature_list.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "components/autofill/content/common/mojom/autofill_agent.mojom.h"
#include "components/autofill/content/common/mojom/autofill_driver.mojom.h"
#include "components/autofill/content/renderer/autofill_agent.h"
#include "components/autofill/content/renderer/form_autofill_util.h"
#include "components/autofill/content/renderer/timing.h"
#include "components/autofill/core/common/autocomplete_parsing_util.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/email_verification_params.h"
#include "components/autofill/core/common/form_data.h"
#include "content/public/renderer/render_frame.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_document.h"
#include "third_party/blink/public/web/web_form_control_element.h"
#include "third_party/blink/public/web/web_form_element.h"
#include "third_party/blink/public/web/web_input_element.h"
#include "third_party/blink/public/web/web_local_frame.h"

namespace autofill {

namespace {

// Finds the hidden email verification token field associated with the given
// email field.
// It looks for a hidden input field within the same form that has the
// "email-verification-token" autocomplete attribute.
blink::WebFormControlElement FindTokenFieldForEmailField(
    blink::WebDocument document,
    FieldRendererId email_field_id) {
  // Get the email element and its owning form.
  blink::WebFormControlElement email_element =
      form_util::GetFormControlByRendererId(document, email_field_id);
  if (!email_element) {
    return blink::WebFormControlElement();
  }
  blink::WebFormElement form_element = email_element.GetOwningFormForAutofill();

  // Scan all control elements in the form to find the hidden token field.
  if (!base::FeatureList::IsEnabled(features::kAutofillRequireSameDocument)) {
    document = email_element.GetDocument();
  }
  for (const auto& control_element :
       form_util::GetOwnedFormControls(document, form_element)) {
    // The Email Verification specification requires `<input type="hidden">`
    // (`kInputHidden`). `<input hidden>` (HTML `hidden` attribute) is also
    // supported for resilience against common developer mistakes and markup
    // patterns.
    const bool is_hidden = control_element.FormControlTypeForAutofill() ==
                               blink::mojom::FormControlType::kInputHidden ||
                           control_element.HasAttribute("hidden");
    if (!is_hidden) {
      continue;
    }
    // Check if the field has the "email-verification-token" autocomplete
    // attribute.
    std::string autocomplete =
        form_util::GetAutocompleteAttribute(control_element);
    std::optional<AutocompleteParsingResult> parsed =
        ParseAutocompleteAttribute(autocomplete);
    if (parsed && parsed->email_verification_token) {
      return control_element;
    }
  }
  return blink::WebFormControlElement();
}

}  // namespace

EmailVerificationHandler::EmailVerificationHandler(AutofillAgent* agent)
    : blink::WebLocalFrameObserver(agent->unsafe_render_frame()->GetWebFrame()),
      agent_(agent) {}

EmailVerificationHandler::~EmailVerificationHandler() = default;

void EmailVerificationHandler::GetEmailVerificationParams(
    FieldRendererId email_field_id,
    GetEmailVerificationParamsCallback callback) {
  blink::WebFormControlElement token_element =
      FindTokenFieldForEmailField(agent_->GetDocument(), email_field_id);
  if (token_element) {
    // Read the element's internal cryptographic nonce rather than the `nonce`
    // content attribute, which is cleared upon insertion into a document with
    // a header-delivered Content-Security-Policy. See
    // https://html.spec.whatwg.org/multipage/urls-and-fetching.html#nonce-attributes
    std::move(callback).Run(
        EmailVerificationParams(token_element.Nonce().Utf8()));
  } else {
    std::move(callback).Run(std::nullopt);
  }
}

void EmailVerificationHandler::StoreEmailVerificationToken(
    FieldRendererId email_field_id,
    const std::string& email,
    const std::string& token) {
  if (token.empty()) {
    return;
  }

  blink::WebFormControlElement token_element =
      FindTokenFieldForEmailField(agent_->GetDocument(), email_field_id);
  if (!token_element) {
    return;
  }

  email_verification_tokens_[email_field_id] =
      TokenInfo{.token = token,
                .token_field_id = form_util::GetFieldRendererId(token_element),
                .email = email};
}

void EmailVerificationHandler::WillSendSubmitEvent(
    const blink::WebFormElement& form) {
  if (email_verification_tokens_.empty() || form.IsNull()) {
    return;
  }
  blink::WebDocument document = agent_->GetDocument();

  for (const auto& [email_field_id, info] : email_verification_tokens_) {
    blink::WebFormControlElement email_element =
        form_util::GetFormControlByRendererId(document, email_field_id);
    if (email_element && email_element.GetOwningFormForAutofill() == form) {
      // To prevent sharing an Email Verification Token (EVT) generated for a
      // different email address (e.g., if the user edited the email field,
      // cleared it, or selected a different email address after the token was
      // sent to the renderer), verify that the email field's current value
      // still matches the email address used during verification.
      std::u16string current_email = email_element.Value().Utf16();
      std::u16string original_email = base::UTF8ToUTF16(info.email);
      if (base::TrimWhitespace(current_email, base::TRIM_ALL) !=
          base::TrimWhitespace(original_email, base::TRIM_ALL)) {
        continue;
      }

      blink::WebFormControlElement element =
          form_util::GetFormControlByRendererId(document, info.token_field_id);
      if (!element) {
        continue;
      }
      // `SetValue()` and `ExtractFormData()` can synchronously run script that
      // modifies `email_verification_tokens_` and invalidates the references
      // into it, so copy `email_field_id` first.
      const FieldRendererId submitted_email_field_id = email_field_id;
      element.SetValue(blink::WebString::FromUtf8(info.token));

      if (auto* driver = agent_->unsafe_autofill_driver()) {
        if (std::optional<FormData> form_data = agent_->ExtractFormData(
                form.GetDocument(), form_util::GetFormRendererId(form),
                CallTimerState::CallSite::
                    kFormWithEmailVerificationTokenSubmitted)) {
          driver->FormWithEmailVerificationTokenSubmitted(
              *form_data, submitted_email_field_id);
        }
      }
      return;
    }
  }
}

}  // namespace autofill
