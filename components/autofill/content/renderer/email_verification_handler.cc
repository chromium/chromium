// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/content/renderer/email_verification_handler.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "components/autofill/content/common/mojom/autofill_agent.mojom.h"
#include "components/autofill/content/common/mojom/autofill_driver.mojom.h"
#include "components/autofill/content/renderer/autofill_agent.h"
#include "components/autofill/content/renderer/form_autofill_util.h"
#include "components/autofill/content/renderer/timing.h"
#include "components/autofill/core/common/autocomplete_parsing_util.h"
#include "components/autofill/core/common/autofill_constants.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/email_verification_params.h"
#include "components/autofill/core/common/form_data.h"
#include "content/public/renderer/render_frame.h"
#include "net/http/structured_headers.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_document.h"
#include "third_party/blink/public/web/web_element.h"
#include "third_party/blink/public/web/web_form_control_element.h"
#include "third_party/blink/public/web/web_form_element.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_node.h"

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

// Reads and parses the document's last
// `<meta http-equiv="Email-Verification-Accepted-Alg-Values" content="...">`
// direct child of `<head>` as an RFC 8941 Structured Field List of tokens (e.g.
// `"ML-DSA-44, ML-DSA-65"`).
//
// Returns `std::nullopt` when `<head>` contains no matching `<meta>` tag with a
// `content` attribute. Returns an empty vector when the last matching `<meta>`
// tag has an empty, whitespace-only, or unparsable `content` value (failing
// closed). When multiple matching `<meta>` tags are present in `<head>`, the
// last one wins.
//
// https://github.com/WICG/email-verification/issues/67
std::optional<std::vector<std::string>> GetAcceptedAlgsFromDocument(
    blink::WebDocument document) {
  blink::WebElement head = document.Head();
  if (!head) {
    return std::nullopt;
  }

  static constexpr std::string_view kAcceptedAlgsHeaderName =
      "Email-Verification-Accepted-Alg-Values";
  blink::WebElement last_meta;
  for (blink::WebNode node = head.LastChild(); node;
       node = node.PreviousSibling()) {
    blink::WebElement element = node.DynamicTo<blink::WebElement>();
    if (!element || !element.HasHTMLTagName("meta") ||
        !element.HasAttribute("content")) {
      continue;
    }
    if (base::EqualsCaseInsensitiveASCII(
            element.GetAttribute("http-equiv").Utf8(),
            kAcceptedAlgsHeaderName)) {
      last_meta = element;
      break;
    }
  }
  if (!last_meta) {
    return std::nullopt;
  }

  std::optional<net::structured_headers::List> list =
      net::structured_headers::ParseList(
          last_meta.GetAttribute("content").Utf8());
  if (!list) {
    return std::vector<std::string>{};
  }

  // Match the Mojo StructTraits upper bounds,
  // `kMaxEmailVerificationAcceptedAlgs` and `kMaxStringLength`, so pages with
  // oversized `<meta>` markup fail closed gracefully instead of triggering a
  // bad-message kill.
  std::vector<std::string> algs;
  const size_t reserve_count =
      std::min(list->size(), kMaxEmailVerificationAcceptedAlgs);
  algs.reserve(reserve_count);
  absl::flat_hash_set<std::string_view> seen;
  seen.reserve(reserve_count);
  for (const net::structured_headers::ParameterizedMember& member : *list) {
    const net::structured_headers::ParameterizedItem* item = member.GetIfItem();
    if (!item) {
      continue;
    }
    const std::string* token = item->item.GetIfToken();
    if (!token || token->size() > kMaxStringLength) {
      continue;
    }
    if (seen.insert(*token).second) {
      if (algs.size() >= kMaxEmailVerificationAcceptedAlgs) {
        return std::vector<std::string>{};
      }
      algs.push_back(*token);
    }
  }
  return algs;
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
  if (!token_element) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  // Read the element's internal cryptographic nonce rather than the `nonce`
  // content attribute, which is cleared upon insertion into a document with
  // a header-delivered Content-Security-Policy. See
  // https://html.spec.whatwg.org/multipage/urls-and-fetching.html#nonce-attributes
  std::string nonce = token_element.Nonce().Utf8();
  // Match the Mojo StructTraits upper bound, so that pages with an oversized
  // nonce fail closed gracefully instead of triggering a bad-message kill.
  if (nonce.size() > kMaxStringLength) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  std::move(callback).Run(EmailVerificationParams(
      std::move(nonce),
      GetAcceptedAlgsFromDocument(token_element.GetDocument())));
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
