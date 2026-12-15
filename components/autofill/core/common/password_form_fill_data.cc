// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/common/password_form_fill_data.h"

#include <tuple>
#include <unordered_set>
#include <vector>

#include "base/strings/utf_string_conversions.h"
#include "components/autofill/core/common/form_field_data.h"

namespace autofill {

PasswordAndMetadata::PasswordAndMetadata() = default;
PasswordAndMetadata::PasswordAndMetadata(const PasswordAndMetadata&) = default;
PasswordAndMetadata::PasswordAndMetadata(PasswordAndMetadata&&) = default;
PasswordAndMetadata& PasswordAndMetadata::operator=(
    const PasswordAndMetadata&) = default;
PasswordAndMetadata& PasswordAndMetadata::operator=(PasswordAndMetadata&&) =
    default;
PasswordAndMetadata::~PasswordAndMetadata() = default;

TriggeringField::TriggeringField() = default;

TriggeringField::TriggeringField(const FormFieldData& field,
                                 AutofillSuggestionTriggerSource trigger_source,
                                 const std::u16string& typed_username,
                                 const gfx::RectF& bounds)
    : TriggeringField(
          field.global_id(),
          trigger_source,
          field.text_direction(),
          typed_username,
          field.parsed_autocomplete() && field.parsed_autocomplete()->webauthn,
          field.parsed_autocomplete() &&
              field.parsed_autocomplete()->webidentity,
          bounds) {}

TriggeringField::TriggeringField(FieldGlobalId element_id,
                                 AutofillSuggestionTriggerSource trigger_source,
                                 base::i18n::TextDirection text_direction,
                                 const std::u16string& typed_username,
                                 bool show_webauthn_credentials,
                                 bool show_identity_credentials,
                                 const gfx::RectF& bounds)
    : element_id(element_id),
      trigger_source(trigger_source),
      text_direction(text_direction),
      typed_username(typed_username),
      show_webauthn_credentials(show_webauthn_credentials),
      show_identity_credentials(show_identity_credentials),
      bounds(bounds) {}

TriggeringField::TriggeringField(const TriggeringField&) = default;
TriggeringField& TriggeringField::operator=(const TriggeringField&) = default;
TriggeringField::TriggeringField(TriggeringField&&) = default;
TriggeringField& TriggeringField::operator=(TriggeringField&&) = default;
TriggeringField::~TriggeringField() = default;

PasswordSuggestionRequest::PasswordSuggestionRequest(
    TriggeringField field,
    const FormData& form_data,
    FieldGlobalId username_field_id,
    FieldGlobalId password_field_id)
    : field(field),
      form_data(form_data),
      username_field_id(std::move(username_field_id)),
      password_field_id(std::move(password_field_id)) {}

PasswordSuggestionRequest::PasswordSuggestionRequest() = default;
PasswordSuggestionRequest::PasswordSuggestionRequest(
    const PasswordSuggestionRequest&) = default;
PasswordSuggestionRequest& PasswordSuggestionRequest::operator=(
    const PasswordSuggestionRequest&) = default;
PasswordSuggestionRequest::PasswordSuggestionRequest(
    PasswordSuggestionRequest&&) = default;
PasswordSuggestionRequest& PasswordSuggestionRequest::operator=(
    PasswordSuggestionRequest&&) = default;
PasswordSuggestionRequest::~PasswordSuggestionRequest() = default;

PasswordFormFillData::PasswordFormFillData() = default;
PasswordFormFillData::PasswordFormFillData(const PasswordFormFillData&) =
    default;
PasswordFormFillData& PasswordFormFillData::operator=(
    const PasswordFormFillData&) = default;
PasswordFormFillData::PasswordFormFillData(PasswordFormFillData&&) = default;
PasswordFormFillData& PasswordFormFillData::operator=(PasswordFormFillData&&) =
    default;
PasswordFormFillData::~PasswordFormFillData() = default;

PasswordFormFillData MaybeClearPasswordValues(
    const PasswordFormFillData& data) {
  PasswordFormFillData result(data);
  // Grouped credentials belong to weakly affiliated domains and are never
  // autofilled on page load. Strip them completely before crossing IPC so
  // their usernames and realms are not exposed to an untrusted renderer
  // without user interaction. The browser process retains the unfiltered
  // `PasswordFormFillData` for suggestions and explicit filling.
  if (result.preferred_login.is_grouped_affiliation) {
    result.preferred_login = PasswordAndMetadata();
    // Force `wait_for_username` so the renderer never attempts page-load
    // filling with an empty `preferred_login`.
    result.wait_for_username = true;
    result.has_omitted_credentials = true;
  }
  result.has_omitted_credentials |=
      std::erase_if(result.additional_logins,
                    [](const PasswordAndMetadata& credentials) {
                      return credentials.is_grouped_affiliation;
                    }) > 0;

  // In case when there is a username on a page (for example in a hidden
  // field), credentials from |additional_logins| could be used for filling
  // on load. So in case of filling on load nor |password_field| nor
  // |additional_logins| can't be cleared
  bool no_fill_on_page_load =
      result.wait_for_username || result.password_element_renderer_id.is_null();
  if (no_fill_on_page_load) {
    result.preferred_login.password_value.clear();
  }
  for (auto& credentials : result.additional_logins) {
    // Realm is only set for credentials initially associated with a different
    // domain. For security reasons, such credentials are never filled on page
    // load and should not be passed to the renderer.
    if (!credentials.realm.empty() || no_fill_on_page_load) {
      credentials.password_value.clear();
    }
  }
  return result;
}

}  // namespace autofill
