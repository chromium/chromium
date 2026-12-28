// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/common/mojom/autofill_types_mojom_traits.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <variant>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/i18n/rtl.h"
#include "base/i18n/unicode_string_util.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/third_party/icu/icu_utf.h"
#include "components/autofill/core/common/autofill_constants.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/email_verification_params.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/html_field_types.h"
#include "mojo/public/cpp/base/string16_mojom_traits.h"
#include "mojo/public/cpp/base/time_mojom_traits.h"
#include "mojo/public/cpp/bindings/array_data_view.h"
#include "mojo/public/cpp/bindings/string_data_view.h"
#include "ui/gfx/geometry/mojom/geometry_mojom_traits.h"
#include "url/mojom/origin_mojom_traits.h"
#include "url/mojom/url_gurl_mojom_traits.h"

namespace mojo {
namespace {

bool IsValidUTF16(std::u16string_view str) {
  for (size_t i = 0; i < str.size(); ++i) {
    base_icu::UChar32 code_point = 0;
    if (!base::ReadUnicodeCharacter(str, &i, &code_point)) {
      return false;
    }
  }
  return true;
}

}  // namespace

// static
bool StructTraits<autofill::mojom::FrameTokenDataView, autofill::FrameToken>::
    Read(autofill::mojom::FrameTokenDataView data, autofill::FrameToken* out) {
  base::UnguessableToken token;
  if (!data.ReadToken(&token))
    return false;
  if (data.is_local())
    *out = autofill::LocalFrameToken(token);
  else
    *out = autofill::RemoteFrameToken(token);
  return true;
}

// static
bool StructTraits<autofill::mojom::FrameTokenWithPredecessorDataView,
                  autofill::FrameTokenWithPredecessor>::
    Read(autofill::mojom::FrameTokenWithPredecessorDataView data,
         autofill::FrameTokenWithPredecessor* out) {
  if (!data.ReadToken(&out->token))
    return false;
  out->predecessor = data.predecessor();
  return out->predecessor >= -1;
}

// static
bool StructTraits<autofill::mojom::FormRendererIdDataView,
                  autofill::FormRendererId>::
    Read(autofill::mojom::FormRendererIdDataView data,
         autofill::FormRendererId* out) {
  *out = autofill::FormRendererId(data.id());
  return true;
}

// static
bool StructTraits<autofill::mojom::FieldRendererIdDataView,
                  autofill::FieldRendererId>::
    Read(autofill::mojom::FieldRendererIdDataView data,
         autofill::FieldRendererId* out) {
  *out = autofill::FieldRendererId(data.id());
  return true;
}

// static
bool StructTraits<autofill::mojom::FillIdDataView, autofill::FillId>::Read(
    autofill::mojom::FillIdDataView data,
    autofill::FillId* out) {
  base::UnguessableToken id;
  if (!data.ReadId(&id)) {
    return false;
  }
  *out = autofill::FillId(id);
  return true;
}

// static
bool StructTraits<
    autofill::mojom::SelectOptionDataView,
    autofill::SelectOption>::Read(autofill::mojom::SelectOptionDataView data,
                                  autofill::SelectOption* out) {
  if (!data.ReadValue(&out->value))
    return false;
  if (!data.ReadText(&out->text)) {
    return false;
  }
  return true;
}

// static
bool StructTraits<autofill::mojom::AutocompleteParsingResultDataView,
                  autofill::AutocompleteParsingResult>::
    Read(autofill::mojom::AutocompleteParsingResultDataView data,
         autofill::AutocompleteParsingResult* out) {
  if (!data.ReadSection(&out->section))
    return false;
  if (!data.ReadMode(&out->mode))
    return false;
  if (!data.ReadFieldType(&out->field_type))
    return false;
  out->webauthn = data.webauthn();
  out->webidentity = data.webidentity();
  out->email_verification_token = data.email_verification_token();
  return true;
}

// static
bool StructTraits<autofill::mojom::EmailVerificationParamsDataView,
                  autofill::EmailVerificationParams>::
    Read(autofill::mojom::EmailVerificationParamsDataView data,
         autofill::EmailVerificationParams* out) {
  // Cap the length of the nonce, and the number and length of algorithm
  // identifiers, so that a compromised renderer (or an adversarial `<meta>`
  // tag) cannot send arbitrarily large payloads into browser UI-thread
  // processing and async callbacks. The sizes are checked on the serialized
  // views, before anything is copied out of the message.
  mojo::StringDataView nonce;
  data.GetNonceDataView(&nonce);
  if (nonce.value().size() > autofill::kMaxStringLength) {
    return false;
  }

  mojo::ArrayDataView<mojo::StringDataView> algs;
  data.GetAcceptedAlgsDataView(&algs);
  if (!algs.is_null()) {
    if (algs.size() > autofill::kMaxEmailVerificationAcceptedAlgs) {
      return false;
    }
    for (size_t i = 0; i < algs.size(); ++i) {
      mojo::StringDataView alg;
      algs.GetDataView(i, &alg);
      if (alg.value().size() > autofill::kMaxStringLength) {
        return false;
      }
    }
  }

  return data.ReadNonce(&out->nonce) &&
         data.ReadAcceptedAlgs(&out->accepted_algs);
}

// static
bool StructTraits<
    autofill::mojom::FormFieldDataDataView,
    autofill::FormFieldData>::Read(autofill::mojom::FormFieldDataDataView data,
                                   autofill::FormFieldData* out) {
  {
    std::u16string label;
    if (!data.ReadLabel(&label)) {
      return false;
    }
    out->set_label(std::move(label));
  }
  {
    std::u16string name;
    if (!data.ReadName(&name)) {
      return false;
    }
    out->set_name(std::move(name));
  }
  {
    std::u16string id_attribute;
    if (!data.ReadIdAttribute(&id_attribute)) {
      return false;
    }
    out->set_id_attribute(std::move(id_attribute));
  }
  {
    std::u16string name_attribute;
    if (!data.ReadNameAttribute(&name_attribute)) {
      return false;
    }
    out->set_name_attribute(std::move(name_attribute));
  }
  {
    std::u16string value;
    if (!data.ReadValue(&value)) {
      return false;
    }
    out->set_value(std::move(value));
  }
  {
    std::optional<std::u16string> selected_option_text;
    if (!data.ReadSelectedOptionText(&selected_option_text)) {
      return false;
    }
    if (selected_option_text) {
      out->set_selected_option_text(*std::move(selected_option_text));
    }
  }
  {
    std::u16string selected_text;
    if (!data.ReadSelectedText(&selected_text)) {
      return false;
    }
    out->set_selected_text(std::move(selected_text));
  }

  {
    autofill::FormControlType form_control_type;
    if (!data.ReadFormControlType(&form_control_type)) {
      return false;
    }
    out->set_form_control_type(std::move(form_control_type));
  }
  {
    std::string autocomplete_attribute;
    if (!data.ReadAutocompleteAttribute(&autocomplete_attribute)) {
      return false;
    }
    out->set_autocomplete_attribute(std::move(autocomplete_attribute));
  }
  {
    std::optional<autofill::AutocompleteParsingResult> parsed_autocomplete;
    if (!data.ReadParsedAutocomplete(&parsed_autocomplete)) {
      return false;
    }
    out->set_parsed_autocomplete(std::move(parsed_autocomplete));
  }

  {
    std::u16string pattern;
    if (!data.ReadPattern(&pattern)) {
      return false;
    }
    out->set_pattern(std::move(pattern));
  }

  {
    std::u16string placeholder;
    if (!data.ReadPlaceholder(&placeholder)) {
      return false;
    }
    out->set_placeholder(std::move(placeholder));
  }

  {
    std::u16string placeholder_attribute;
    if (!data.ReadPlaceholderAttribute(&placeholder_attribute)) {
      return false;
    }
    out->set_placeholder_attribute(std::move(placeholder_attribute));
  }

  {
    std::u16string css_classes;
    if (!data.ReadCssClasses(&css_classes)) {
      return false;
    }
    out->set_css_classes(std::move(css_classes));
  }

  {
    std::u16string aria_label;
    if (!data.ReadAriaLabel(&aria_label)) {
      return false;
    }
    out->set_aria_label(std::move(aria_label));
  }

  {
    std::u16string aria_description;
    if (!data.ReadAriaDescription(&aria_description)) {
      return false;
    }
    out->set_aria_description(std::move(aria_description));
  }

  {
    std::u16string nonce;
    if (!data.ReadNonce(&nonce)) {
      return false;
    }
    out->set_nonce(std::move(nonce));
  }

  out->set_properties_mask(data.properties_mask());

  {
    autofill::FieldRendererId renderer_id;
    if (!data.ReadRendererId(&renderer_id)) {
      return false;
    }
    out->set_renderer_id(std::move(renderer_id));
  }

  {
    autofill::FormRendererId host_form_id;
    if (!data.ReadHostFormId(&host_form_id)) {
      return false;
    }
    out->set_host_form_id(std::move(host_form_id));
  }

  out->set_form_control_ax_id(data.form_control_ax_id());
  out->set_max_length(data.max_length());
  out->set_is_autofilled_according_to_renderer(
      data.is_autofilled_according_to_renderer());

  out->set_is_focusable(data.is_focusable());
  out->set_is_visible(data.is_visible());
  out->set_should_autocomplete(data.should_autocomplete());

  {
    autofill::FormFieldData::RoleAttribute role;
    if (!data.ReadRole(&role)) {
      return false;
    }
    out->set_role(std::move(role));
  }

  {
    base::i18n::TextDirection text_direction;
    if (!data.ReadTextDirection(&text_direction)) {
      return false;
    }
    out->set_text_direction(std::move(text_direction));
  }

  out->set_is_enabled(data.is_enabled());
  out->set_is_readonly(data.is_readonly());
  {
    std::u16string user_input;
    if (!data.ReadUserInput(&user_input)) {
      return false;
    }
    out->set_user_input(std::move(user_input));
  }

  out->set_allows_writing_suggestions(data.allows_writing_suggestions());

  {
    std::vector<autofill::SelectOption> options;
    if (!data.ReadOptions(&options)) {
      return false;
    }
    out->set_options(std::move(options));
  }

  {
    autofill::FormFieldData::LabelSource label_source;
    if (!data.ReadLabelSource(&label_source)) {
      return false;
    }
    out->set_label_source(std::move(label_source));
  }

  {
    gfx::RectF bounds;
    if (!data.ReadBounds(&bounds)) {
      return false;
    }
    out->set_bounds(std::move(bounds));
  }

  {
    std::vector<autofill::SelectOption> datalist_options;
    if (!data.ReadDatalistOptions(&datalist_options)) {
      return false;
    }
    out->set_datalist_options(std::move(datalist_options));
  }

  out->set_force_override(data.force_override());

  return true;
}

// static
bool StructTraits<autofill::mojom::FormFieldData_FillDataDataView,
                  autofill::FormFieldData::FillData>::
    Read(autofill::mojom::FormFieldData_FillDataDataView data,
         autofill::FormFieldData::FillData* out) {
  if (!data.ReadValue(&out->value)) {
    return false;
  }
  if (!data.ReadSelectedOptionText(&out->selected_option_text)) {
    return false;
  }
  if (!data.ReadRendererId(&out->renderer_id)) {
    return false;
  }
  if (!data.ReadHostFormId(&out->host_form_id)) {
    return false;
  }
  out->is_autofilled = data.is_autofilled();
  out->force_override = data.force_override();
  out->is_sensitive = data.is_sensitive();
  return true;
}

// static
bool StructTraits<autofill::mojom::ButtonTitleInfoDataView,
                  autofill::ButtonTitleInfo>::
    Read(autofill::mojom::ButtonTitleInfoDataView data,
         autofill::ButtonTitleInfo* out) {
  return data.ReadTitle(&out->first) && data.ReadType(&out->second);
}

// static
bool StructTraits<autofill::mojom::FormDataDataView, autofill::FormData>::Read(
    autofill::mojom::FormDataDataView data,
    autofill::FormData* out) {
  {
    std::u16string id_attribute;
    if (!data.ReadIdAttribute(&id_attribute)) {
      return false;
    }
    out->set_id_attribute(std::move(id_attribute));
  }
  {
    std::u16string name_attribute;
    if (!data.ReadNameAttribute(&name_attribute)) {
      return false;
    }
    out->set_name_attribute(std::move(name_attribute));
  }
  {
    std::u16string name;
    if (!data.ReadName(&name)) {
      return false;
    }
    out->set_name(std::move(name));
  }
  {
    std::vector<autofill::ButtonTitleInfo> button_titles;
    if (!data.ReadButtonTitles(&button_titles)) {
      return false;
    }
    out->set_button_titles(std::move(button_titles));
  }
  {
    GURL action;
    if (!data.ReadAction(&action)) {
      return false;
    }
    out->set_action(std::move(action));
  }
  out->set_is_action_empty(data.is_action_empty());
  {
    autofill::FormRendererId renderer_id;
    if (!data.ReadRendererId(&renderer_id)) {
      return false;
    }
    out->set_renderer_id(std::move(renderer_id));
  }
  {
    std::vector<autofill::FrameTokenWithPredecessor> child_frames;
    if (!data.ReadChildFrames(&child_frames)) {
      return false;
    }
    out->set_child_frames(std::move(child_frames));
  }
  {
    autofill::mojom::SubmissionIndicatorEvent submission_event;
    if (!data.ReadSubmissionEvent(&submission_event)) {
      return false;
    }
    out->set_submission_event(submission_event);
  }
  {
    std::vector<autofill::FormFieldData> fields;
    if (!data.ReadFields(&fields)) {
      return false;
    }
    out->set_fields(std::move(fields));
  }
  {
    std::vector<autofill::FieldRendererId> username_predictions;
    if (!data.ReadUsernamePredictions(&username_predictions)) {
      return false;
    }
    out->set_username_predictions(std::move(username_predictions));
  }
  out->set_is_gaia_with_skip_save_password_form(
      data.is_gaia_with_skip_save_password_form());
  out->set_likely_contains_captcha(data.likely_contains_captcha());
  return std::ranges::all_of(
      out->child_frames(),
      [&](int predecessor) {
        return predecessor == -1 ||
               base::checked_cast<size_t>(predecessor) < out->fields().size();
      },
      &autofill::FrameTokenWithPredecessor::predecessor);
}

// static
bool StructTraits<autofill::mojom::FormFieldDataPredictionsDataView,
                  autofill::FormFieldDataPredictions>::
    Read(autofill::mojom::FormFieldDataPredictionsDataView data,
         autofill::FormFieldDataPredictions* out) {
  if (!data.ReadHostFormSignature(&out->host_form_signature)) {
    return false;
  }
  if (!data.ReadHostFormStructuralSignature(
          &out->host_form_structural_signature)) {
    return false;
  }
  if (!data.ReadSignature(&out->signature)) {
    return false;
  }
  if (!data.ReadHeuristicType(&out->heuristic_type)) {
    return false;
  }
  if (!data.ReadPwmMlType(&out->pwm_ml_type)) {
    return false;
  }
  if (!data.ReadServerType(&out->server_type)) {
    return false;
  }
  if (!data.ReadHtmlType(&out->html_type)) {
    return false;
  }
  if (!data.ReadOverallType(&out->overall_type)) {
    return false;
  }
  if (!data.ReadAttributeTypes(&out->attribute_types)) {
    return false;
  }
  if (!data.ReadFormatString(&out->format_string)) {
    return false;
  }
  if (!data.ReadParseableName(&out->parseable_name)) {
    return false;
  }
  if (!data.ReadSection(&out->section)) {
    return false;
  }
  out->rank = data.rank();
  out->rank_in_signature_group = data.rank_in_signature_group();
  out->rank_in_host_form = data.rank_in_host_form();
  out->rank_in_host_form_signature_group =
      data.rank_in_host_form_signature_group();
  out->did_trigger_javascript_autofill = data.did_trigger_javascript_autofill();

  return true;
}

// static
bool StructTraits<autofill::mojom::FormDataPredictionsDataView,
                  autofill::FormDataPredictions>::
    Read(autofill::mojom::FormDataPredictionsDataView data,
         autofill::FormDataPredictions* out) {
  if (!data.ReadData(&out->data))
    return false;
  if (!data.ReadSignature(&out->signature))
    return false;
  if (!data.ReadAlternativeSignature(&out->alternative_signature)) {
    return false;
  }
  if (!data.ReadStructuralFormSignature(&out->structural_form_signature)) {
    return false;
  }
  if (!data.ReadFields(&out->fields))
    return false;

  return true;
}

// static
const std::u16string& StructTraits<autofill::mojom::PasswordAndMetadataDataView,
                                   autofill::PasswordAndMetadata>::
    username_value(const autofill::PasswordAndMetadata& r) {
  // Grouped credentials must be stripped by `MaybeClearPasswordValues()` before
  // crossing Mojo IPC so their usernames and realms are not exposed to the
  // renderer.
  CHECK(!r.is_grouped_affiliation);
  return r.username_value;
}

// static
bool StructTraits<autofill::mojom::PasswordAndMetadataDataView,
                  autofill::PasswordAndMetadata>::
    Read(autofill::mojom::PasswordAndMetadataDataView data,
         autofill::PasswordAndMetadata* out) {
  if (!data.ReadUsernameValue(&out->username_value)) {
    return false;
  }
  if (!data.ReadPasswordValue(&out->password_value)) {
    return false;
  }
  if (!data.ReadRealm(&out->realm))
    return false;

  out->uses_account_store = data.uses_account_store();

  return true;
}

// static
bool StructTraits<autofill::mojom::PasswordFormFillDataDataView,
                  autofill::PasswordFormFillData>::
    Read(autofill::mojom::PasswordFormFillDataDataView data,
         autofill::PasswordFormFillData* out) {
  if (!data.ReadFormRendererId(&out->form_renderer_id) ||
      !data.ReadUrl(&out->url) ||
      !data.ReadUsernameElementRendererId(&out->username_element_renderer_id) ||
      !data.ReadPasswordElementRendererId(&out->password_element_renderer_id) ||
      !data.ReadPreferredLogin(&out->preferred_login) ||
      !data.ReadAdditionalLogins(&out->additional_logins) ||
      !data.ReadSuggestionBannedFields(&out->suggestion_banned_fields)) {
    return false;
  }

  out->wait_for_username = data.wait_for_username();
  out->has_omitted_credentials = data.has_omitted_credentials();

  return true;
}

// static
bool StructTraits<autofill::mojom::PasswordFormGenerationDataDataView,
                  autofill::PasswordFormGenerationData>::
    Read(autofill::mojom::PasswordFormGenerationDataDataView data,
         autofill::PasswordFormGenerationData* out) {
  return data.ReadNewPasswordRendererId(&out->new_password_renderer_id) &&
         data.ReadConfirmationPasswordRendererId(
             &out->confirmation_password_renderer_id);
}

// static
bool StructTraits<autofill::mojom::PasswordGenerationUIDataDataView,
                  autofill::password_generation::PasswordGenerationUIData>::
    Read(autofill::mojom::PasswordGenerationUIDataDataView data,
         autofill::password_generation::PasswordGenerationUIData* out) {
  if (!data.ReadBounds(&out->bounds))
    return false;

  out->max_length = data.max_length();
  out->is_generation_element_password_type =
      data.is_generation_element_password_type();
  out->generation_rejected = data.generation_rejected();

  return data.ReadGenerationElementId(&out->generation_element_id) &&
         data.ReadGenerationElement(&out->generation_element) &&
         data.ReadTextDirection(&out->text_direction) &&
         data.ReadFormData(&out->form_data);
}

// static
bool StructTraits<autofill::mojom::TriggeringFieldDataView,
                  autofill::TriggeringField>::
    Read(autofill::mojom::TriggeringFieldDataView data,
         autofill::TriggeringField* out) {
  out->show_webauthn_credentials = data.show_webauthn_credentials();
  out->show_identity_credentials = data.show_identity_credentials();

  return data.ReadElementId(&out->element_id.renderer_id) &&
         data.ReadTriggerSource(&out->trigger_source) &&
         data.ReadTextDirection(&out->text_direction) &&
         data.ReadTypedUsername(&out->typed_username) &&
         data.ReadBounds(&out->bounds);
}

// static
bool StructTraits<autofill::mojom::PasswordSuggestionRequestDataView,
                  autofill::PasswordSuggestionRequest>::
    Read(autofill::mojom::PasswordSuggestionRequestDataView data,
         autofill::PasswordSuggestionRequest* out) {
  return data.ReadField(&out->field) && data.ReadFormData(&out->form_data) &&
         data.ReadUsernameFieldId(&out->username_field_id.renderer_id) &&
         data.ReadPasswordFieldId(&out->password_field_id.renderer_id);
}

bool StructTraits<
    autofill::mojom::ParsingResultDataView,
    autofill::ParsingResult>::Read(autofill::mojom::ParsingResultDataView data,
                                   autofill::ParsingResult* out) {
  return data.ReadUsernameRendererId(&out->username_renderer_id) &&
         data.ReadPasswordRendererId(&out->password_renderer_id) &&
         data.ReadNewPasswordRendererId(&out->new_password_renderer_id) &&
         data.ReadConfirmPasswordRendererId(&out->confirm_password_renderer_id);
}

// static
std::string_view StructTraits<autofill::mojom::ValidatedStringDataView,
                              std::string>::str(const std::string& input) {
  if (!base::FeatureList::IsEnabled(
          autofill::features::kBetterValidationForStringsFromRenderer)) {
    return input;
  }
  std::string_view truncated =
      input.size() > autofill::kMaxStringLength
          ? base::TruncateUTF8ToByteSize(input, autofill::kMaxStringLength)
          : input;
  // `IsStringUTF8` matches `TruncateUTF8ToByteSize`, which rejects Unicode
  // non-characters (unlike `ValidatedString16`, which allows them).
  return base::IsStringUTF8(truncated) ? truncated : std::string_view();
}

// static
bool StructTraits<autofill::mojom::ValidatedStringDataView, std::string>::Read(
    autofill::mojom::ValidatedStringDataView data,
    std::string* out) {
  std::string_view str;
  if (!data.ReadStr(&str)) {
    return false;
  }
  if (base::FeatureList::IsEnabled(
          autofill::features::kBetterValidationForStringsFromRenderer) &&
      (str.size() > autofill::kMaxStringLength || !base::IsStringUTF8(str))) {
    return false;
  }
  *out = std::string(str);
  return true;
}

// static
std::u16string_view
StructTraits<autofill::mojom::ValidatedString16DataView, std::u16string>::str(
    const std::u16string& input) {
  if (!base::FeatureList::IsEnabled(
          autofill::features::kBetterValidationForStringsFromRenderer)) {
    return input;
  }
  std::u16string_view truncated = base::i18n::TruncateUTF16ToCodeUnitSize(
      input, autofill::kMaxStringLength);
  return IsValidUTF16(truncated) ? truncated : std::u16string_view();
}

// static
bool StructTraits<autofill::mojom::ValidatedString16DataView, std::u16string>::
    Read(autofill::mojom::ValidatedString16DataView data, std::u16string* out) {
  if (!base::FeatureList::IsEnabled(
          autofill::features::kBetterValidationForStringsFromRenderer)) {
    return data.ReadStr(out);
  }
  mojo_base::mojom::String16DataView str_data_view;
  data.GetStrDataView(&str_data_view);
  mojo::ArrayDataView<uint16_t> view;
  str_data_view.GetDataDataView(&view);
  if (view.size() > autofill::kMaxStringLength) {
    return false;
  }
  if (!data.ReadStr(out)) {
    return false;
  }
  if (!IsValidUTF16(*out)) {
    return false;
  }
  return true;
}

}  // namespace mojo
