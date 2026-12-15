// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_COMMON_PASSWORD_FORM_FILL_DATA_H_
#define COMPONENTS_AUTOFILL_CORE_COMMON_PASSWORD_FORM_FILL_DATA_H_

#include <optional>
#include <vector>

#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/unique_ids.h"

namespace autofill {

// Contains renderer ids of password related elements found by the form parser.
struct ParsingResult {
  FieldRendererId username_renderer_id;
  FieldRendererId password_renderer_id;
  FieldRendererId new_password_renderer_id;
  FieldRendererId confirm_password_renderer_id;
};

struct PasswordAndMetadata {
  PasswordAndMetadata();
  PasswordAndMetadata(const PasswordAndMetadata&);
  PasswordAndMetadata(PasswordAndMetadata&&);
  PasswordAndMetadata& operator=(const PasswordAndMetadata&);
  PasswordAndMetadata& operator=(PasswordAndMetadata&&);
  ~PasswordAndMetadata();

  friend bool operator==(const PasswordAndMetadata& lhs,
                         const PasswordAndMetadata& rhs) = default;

  std::u16string username_value;
  std::u16string password_value;
  std::optional<std::u16string> backup_password_value;
  std::string realm;
  bool uses_account_store = false;
  // Browser-only; not serialized over Mojo because grouped credentials are
  // stripped before sending `PasswordFormFillData` to the renderer.
  bool is_grouped_affiliation = false;
};

// Minimal struct that describes and identifies a form field which triggered a
// `PasswordSuggestionRequest`. Should be a password or username field.
struct TriggeringField {
  TriggeringField();
  TriggeringField(const FormFieldData& field,
                  AutofillSuggestionTriggerSource trigger_source,
                  const std::u16string& typed_username,
                  const gfx::RectF& bounds);
  TriggeringField(FieldGlobalId element_id,
                  AutofillSuggestionTriggerSource trigger_source,
                  base::i18n::TextDirection text_direction,
                  const std::u16string& typed_username,
                  bool show_webauthn_credentials,
                  bool show_identity_credentials,
                  const gfx::RectF& bounds);
  TriggeringField(const TriggeringField&);
  TriggeringField& operator=(const TriggeringField&);
  TriggeringField(TriggeringField&&);
  TriggeringField& operator=(TriggeringField&&);
  ~TriggeringField();

  // The unique renderer id of the field that the user has clicked.
  FieldGlobalId element_id;
  // Describes the way suggestion generation for this field was triggered.
  AutofillSuggestionTriggerSource trigger_source =
      AutofillSuggestionTriggerSource ::kUnspecified;
  // Direction of the text for the triggering field.
  base::i18n::TextDirection text_direction = base::i18n::UNKNOWN_DIRECTION;
  // The value of the username field. This will be empty if the suggestion
  // generation is triggered on a password field.
  std::u16string typed_username;
  // Specifies whether the field is suitable to show webauthn credentials.
  bool show_webauthn_credentials = false;
  // Specifies whether the field is suitable to show federated identity
  // credentials.
  bool show_identity_credentials = false;
  // Location at which to display the popup.
  gfx::RectF bounds;
};

// Structure used to trigger password suggestion generation.
struct PasswordSuggestionRequest {
  PasswordSuggestionRequest(TriggeringField field,
                            const FormData& form_data,
                            FieldGlobalId username_field_id,
                            FieldGlobalId password_field_id);

  PasswordSuggestionRequest();
  PasswordSuggestionRequest(const PasswordSuggestionRequest&);
  PasswordSuggestionRequest& operator=(const PasswordSuggestionRequest&);
  PasswordSuggestionRequest(PasswordSuggestionRequest&&);
  PasswordSuggestionRequest& operator=(PasswordSuggestionRequest&&);
  ~PasswordSuggestionRequest();

  // Information to identify and locate the triggering field.
  TriggeringField field;
  // A web form extracted from the DOM that contains the triggering field.
  FormData form_data;
  // The username field in the `form_data.fields`. If the password form doesn't
  // contain the username field, this value is the null FieldGlobalId. Either
  // this or `password_field_index` should be non-null.
  FieldGlobalId username_field_id;
  // The password field in the `form_data.fields`. If the password form doesn't
  // contain the password field, this value is the null FieldGlobalId. Either
  // this or `username_field_index` should be non-null.
  FieldGlobalId password_field_id;
};

// Structure used for autofilling password forms. Note that the realms in this
// struct are only set when the password's realm differs from the realm of the
// form that we are filling.
struct PasswordFormFillData {
  using LoginCollection = std::vector<PasswordAndMetadata>;

  PasswordFormFillData();
  PasswordFormFillData(const PasswordFormFillData&);
  PasswordFormFillData& operator=(const PasswordFormFillData&);
  PasswordFormFillData(PasswordFormFillData&&);
  PasswordFormFillData& operator=(PasswordFormFillData&&);
  ~PasswordFormFillData();

  // Contains the unique renderer form id.
  // If there is no form tag then |form_renderer_id|.is_null().
  // Username and Password elements renderer ids are in
  // |username_field.renderer_id| and |password_field.renderer_id|
  // correspondingly.
  FormRendererId form_renderer_id;

  // An URL consisting of the scheme, host, port and path; the rest is stripped.
  GURL url;

  // Identifiers of the username and password fields.
  FieldRendererId username_element_renderer_id;
  FieldRendererId password_element_renderer_id;

  // The preferred credential. See |IsBetterMatch| for how it is selected.
  PasswordAndMetadata preferred_login;

  // A list of other matching username->PasswordAndMetadata pairs for the form.
  LoginCollection additional_logins;

  // Tells us whether we need to wait for the user to enter a valid username
  // before we autofill the password. By default, this is off unless the
  // PasswordManager determined there is an additional risk associated with this
  // form. This can happen, for example, if action URI's of the observed form
  // and our saved representation don't match up.
  bool wait_for_username = false;

  // Fields that are banned from Password Manager filling suggestion.
  std::vector<FieldRendererId> suggestion_banned_fields;

  // True if one or more credentials (for example, grouped-affiliation
  // credentials) were intentionally omitted from `preferred_login` or
  // `additional_logins` before sending this struct to the renderer. When true,
  // the renderer must not suppress username-field suggestion requests based on
  // local prefix matching against the remaining credentials, because the
  // browser process retains the complete credential list and performs the
  // authoritative filtering.
  bool has_omitted_credentials = false;
};

// Returns a sanitized copy of `data` safe to send to the renderer, clearing or
// omitting credential data that must not be exposed before user interaction
// (such as passwords when page-load filling is disallowed, and
// grouped-affiliation credentials).
PasswordFormFillData MaybeClearPasswordValues(const PasswordFormFillData& data);

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_COMMON_PASSWORD_FORM_FILL_DATA_H_
