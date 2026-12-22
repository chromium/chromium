// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/autofill/ios/browser/autofill_util.h"

#import <stddef.h>

#import <algorithm>
#import <optional>
#import <utility>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/json/json_reader.h"
#import "base/json/json_writer.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/time/time.h"
#import "base/types/optional_ref.h"
#import "base/values.h"
#import "components/autofill/core/browser/autofill_field.h"
#import "components/autofill/core/common/autocomplete_parsing_util.h"
#import "components/autofill/core/common/autofill_features.h"
#import "components/autofill/core/common/autofill_util.h"
#import "components/autofill/core/common/field_data_manager.h"
#import "components/autofill/core/common/form_data.h"
#import "components/autofill/core/common/form_field_data.h"
#import "components/autofill/core/common/signatures.h"
#import "components/autofill/ios/common/features.h"
#import "components/autofill/ios/common/javascript_feature_util.h"
#import "components/security_state/core/security_state.h"
#import "components/security_state/ios/security_state_utils.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/security/ssl_status.h"
#import "ios/web/public/web_state.h"
#import "net/base/url_util.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace autofill {

namespace {

using autofill::FormControlType;
using base::NumberToString;
using base::StringToUint;

// The timeout for any JavaScript call in this file.
constexpr base::TimeDelta kJavaScriptExecutionTimeout = base::Seconds(5);

// Runs |callback| with the NSString value of |res|.
// |callback| must be non-null.
void ConvertValueToNSString(base::OnceCallback<void(NSString*)> callback,
                            const base::Value* res) {
  DCHECK(!callback.is_null());

  NSString* result = nil;
  if (res && res->is_string()) {
    result = base::SysUTF8ToNSString(res->GetString());
  }
  std::move(callback).Run(result);
}

// Runs |callback| with the BOOL value of |res|. |callback| must be non-null.
void ConvertValueToBool(base::OnceCallback<void(BOOL)> callback,
                        const base::Value* res) {
  DCHECK(!callback.is_null());

  BOOL result = NO;
  if (res && res->is_bool()) {
    result = res->GetBool();
  }
  std::move(callback).Run(result);
}

// Extracts a single child frame's data from the JSON dictionary into a
// FrameTokenWithPredecessor object. Returns false if the data could not be
// extracted.
std::optional<FrameTokenWithPredecessor> ExtractRemoteFrameToken(
    const base::DictValue& frame_data) {
  const std::string* frame_id = frame_data.FindString("token");
  if (!frame_id) {
    return std::nullopt;
  }

  std::optional<base::UnguessableToken> token =
      DeserializeJavaScriptFrameId(*frame_id);
  if (!token) {
    return std::nullopt;
  }

  const std::optional<int> predecessor =
      frame_data.FindDouble("predecessor").transform([](double x) {
        return base::saturated_cast<int>(x);
      });
  if (!predecessor || *predecessor < -1) {
    return std::nullopt;
  }

  FrameTokenWithPredecessor result;
  result.token = RemoteFrameToken(*token);
  result.predecessor = *predecessor;
  return result;
}

// Extracts the child frames from the JSON dictionary. Returns an empty vector
// if the data could not be extracted or is invalid for a form with
// `num_fields` fields.
std::vector<FrameTokenWithPredecessor> ExtractChildFrames(
    const base::DictValue& form,
    size_t num_fields) {
  std::vector<FrameTokenWithPredecessor> child_frames;
  if (const base::ListValue* child_frames_list =
          form.FindList("child_frames")) {
    for (const auto& frame_dict : *child_frames_list) {
      if (!frame_dict.is_dict()) {
        continue;
      }
      if (std::optional<FrameTokenWithPredecessor> token =
              ExtractRemoteFrameToken(frame_dict.GetDict())) {
        child_frames.push_back(*std::move(token));
      }
    }
  }
  // Validate that the child frames occur in ascending order.
  if (!std::ranges::is_sorted(child_frames, {},
                              &FrameTokenWithPredecessor::predecessor)) {
    child_frames.clear();
  }
  // Validate that every predecessor is either -1 or the index of a field of
  // the form. The mojo traits of FormData enforce the same on other platforms.
  if (std::ranges::any_of(
          child_frames,
          [&](int predecessor) {
            return std::cmp_greater_equal(predecessor, num_fields);
          },
          &FrameTokenWithPredecessor::predecessor)) {
    child_frames.clear();
  }
  return child_frames;
}

}  // namespace

bool IsContextSecureForWebState(const web::WebState* web_state) {
  // This implementation differs slightly from other platforms. Other platforms'
  // implementations check for the presence of active mixed content, but because
  // the iOS web view blocks active mixed content without an option to run it,
  // there is no need to check for active mixed content here.
  CHECK(web_state, base::NotFatalUntil::M165);
  const std::optional<security_state::CommittedSecurityContext> context =
      security_state::GetCommittedSecurityContextForWebState(web_state);
  if (!context || context->malicious_content_status !=
                      security_state::MALICIOUS_CONTENT_STATUS_NONE) {
    return false;
  }

  if (net::IsLocalhost(context->url)) {
    return true;
  }

  if (context->security_level == security_state::DANGEROUS) {
    return false;
  }

  return context->url.SchemeIsCryptographic() &&
         context->ssl_status.certificate &&
         !net::IsCertStatusError(context->ssl_status.cert_status);
}

std::unique_ptr<base::Value> ParseJson(NSString* json_string) {
  std::optional<base::Value> json_value =
      base::JSONReader::Read(base::SysNSStringToUTF8(json_string),
                             base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  if (!json_value) {
    return nullptr;
  }
  return base::Value::ToUniquePtrValue(std::move(*json_value));
}

std::optional<base::UnguessableToken> DeserializeJavaScriptFrameId(
    const std::string& frame_id) {
  // A valid ID is 128 bits, or 32 hex digits.
  if (frame_id.length() != 32) {
    return std::nullopt;
  }

  // Break string into first and last 16 hex digits.
  std::string high_hex = frame_id.substr(0, 16);
  std::string low_hex = frame_id.substr(16);

  uint64_t high, low;
  if (!base::HexStringToUInt64(high_hex, &high) ||
      !base::HexStringToUInt64(low_hex, &low)) {
    return std::nullopt;
  }

  return base::UnguessableToken::Deserialize(high, low);
}

std::optional<std::vector<FormData>> ExtractFormsData(
    NSString* forms_json,
    base::optional_ref<const std::u16string> form_name_filter,
    const GURL& main_frame_url,
    const url::Origin& frame_origin,
    const GURL& form_frame_url,
    const FieldDataManager& field_data_manager,
    const std::string& frame_id,
    LocalFrameToken host_frame) {
  std::unique_ptr<base::Value> forms_value = ParseJson(forms_json);
  if (!forms_value) {
    return std::nullopt;
  }

  // Returned data should be a list of forms.
  if (!forms_value->is_list()) {
    return std::nullopt;
  }

  // Iterate through all the extracted forms and copy the data from JSON into
  // BrowserAutofillManager structures.
  const base::ListValue& form_list = forms_value->GetList();
  std::vector<FormData> forms_data;
  forms_data.reserve(form_list.size());
  for (const auto& form_value : form_list) {
    const auto* form_dict = form_value.GetIfDict();
    if (!form_dict) {
      continue;
    }

    if (base::expected<FormData, ExtractFormDataFailure> form = ExtractFormData(
            *form_dict, form_name_filter, main_frame_url, frame_origin,
            form_frame_url, field_data_manager, frame_id, host_frame);
        form.has_value()) {
      forms_data.push_back(std::move(form).value());
    }
  }
  return forms_data;
}

base::expected<FormData, ExtractFormDataFailure> ExtractFormData(
    const base::DictValue& form,
    base::optional_ref<const std::u16string> form_name_filter,
    const GURL& main_frame_url,
    const url::Origin& form_frame_origin,
    const GURL& form_frame_url,
    const FieldDataManager& field_data_manager,
    const std::string& frame_id,
    LocalFrameToken host_frame) {
  FormData form_data;
  // Form data is copied into a FormData object field-by-field.
  const std::string* name = form.FindString("name");
  if (!name) {
    return base::unexpected(ExtractFormDataFailure::kMissingName);
  }
  form_data.set_name(base::UTF8ToUTF16(*name));
  if (form_name_filter && *form_name_filter != form_data.name()) {
    return base::unexpected(ExtractFormDataFailure::kFilteredNameMismatch);
  }

  // Origin is mandatory.
  const std::string* origin_ptr = form.FindString("origin");
  if (!origin_ptr) {
    return base::unexpected(ExtractFormDataFailure::kMissingOrigin);
  }
  std::u16string origin = base::UTF8ToUTF16(*origin_ptr);

  // Use GURL object to verify origin of host frame URL.
  form_data.set_url(GURL(origin));
  if (base::FeatureList::IsEnabled(kAutofillExtractFullUrlOnIOs)) {
    form_data.set_full_url(StripAuth(form_frame_url));
  }
  if (!form_frame_origin.IsSameOriginWith(form_data.url())) {
    return base::unexpected(ExtractFormDataFailure::kOriginMismatch);
  }

  // Frame ID of the frame containing this form is mandatory.
  const std::string* host_frame_param = form.FindString("host_frame");
  if (!host_frame_param) {
    return base::unexpected(ExtractFormDataFailure::kMissingHostFrame);
  }

  // Use provided isolated world host frame or derive it from frame id.
  // Autofill works with isolated world frames, so frame id can only be used as
  // host frame if the forms were extracted in the isolated world.
  if (host_frame) {
    form_data.set_host_frame(host_frame);
  } else if (std::optional<base::UnguessableToken> host_frame_token =
                 DeserializeJavaScriptFrameId(*host_frame_param)) {
    form_data.set_host_frame(LocalFrameToken(*host_frame_token));
  } else {
    return base::unexpected(ExtractFormDataFailure::kInvalidHostFrame);
  }

  if (*host_frame_param != frame_id) {
    // Invalidate parsing when the frame for which extraction was done
    // doesn't correspond to the frame where extraction actually happened.
    // This is to prevent associating the form data with the wrong frame.
    return base::unexpected(ExtractFormDataFailure::kFrameIdMismatch);
  }

  // main_frame_origin is used for logging UKM.
  form_data.set_main_frame_origin(url::Origin::Create(main_frame_url));

  const std::string* renderer_id = form.FindString("renderer_id");
  if (renderer_id && !renderer_id->empty()) {
    FormRendererId form_renderer_id;
    StringToUint(*renderer_id, &form_renderer_id.value());
    form_data.set_renderer_id(form_renderer_id);
  } else {
    form_data.set_renderer_id(FormRendererId());
  }

  // Action is optional.
  if (const std::string* action = form.FindString("action")) {
    form_data.set_action(GURL(*action));
  }

  // Optional fields.
  if (const std::string* name_attribute = form.FindString("name_attribute")) {
    form_data.set_name_attribute(base::UTF8ToUTF16(*name_attribute));
  }
  if (const std::string* id_attribute = form.FindString("id_attribute")) {
    form_data.set_id_attribute(base::UTF8ToUTF16(*id_attribute));
  }

  // Field list (mandatory) is extracted.
  const base::ListValue* fields_list = form.FindList("fields");
  if (!fields_list) {
    return base::unexpected(ExtractFormDataFailure::kMissingFields);
  }
  std::vector<FormFieldData> fields;
  fields.reserve(fields_list->size());
  for (const auto& field_dict : *fields_list) {
    FormFieldData field_data;
    if (field_dict.is_dict() &&
        ExtractFormFieldData(field_dict.GetDict(), field_data_manager,
                             &field_data)) {
      // Some data is extracted at the form level, but also appears at the
      // field level. Reuse the extracted values.
      field_data.set_host_form_id(form_data.renderer_id());
      field_data.set_host_frame(form_data.host_frame());
      field_data.set_origin(form_frame_origin);

      fields.push_back(std::move(field_data));
    } else {
      return base::unexpected(ExtractFormDataFailure::kInvalidField);
    }
  }
  form_data.set_fields(std::move(fields));

  // The child frames are extracted after the fields because their validation
  // depends on the number of fields.
  form_data.set_child_frames(
      ExtractChildFrames(form, form_data.fields().size()));

  FormSignature form_signature = CalculateFormSignature(form_data);
  FormSignature structural_form_signature =
      CalculateStructuralFormSignature(form_data);
  std::vector<FormFieldData> form_fields = form_data.ExtractFields();
  for (FormFieldData& field : form_fields) {
    field.set_host_form_signature(form_signature);
    field.set_host_form_structural_signature(structural_form_signature);
  }
  form_data.set_fields(std::move(form_fields));
  return form_data;
}

bool ExtractFormFieldData(const base::DictValue& field,
                          const FieldDataManager& field_data_manager,
                          FormFieldData* field_data) {
  const std::string* name;
  const std::string* form_control_type_string;
  if (!(name = field.FindString("name")) ||
      !(form_control_type_string = field.FindString("form_control_type"))) {
    return false;
  }

  std::optional<FormControlType> form_control_type =
      StringToFormControlTypeDiscouraged(*form_control_type_string);
  if (!form_control_type) {
    return false;
  }

  field_data->set_name(base::UTF8ToUTF16(*name));
  field_data->set_form_control_type(*form_control_type);

  const std::string* renderer_id = field.FindString("renderer_id");
  if (renderer_id && !renderer_id->empty()) {
    FieldRendererId field_renderer_id;
    StringToUint(*renderer_id, &field_renderer_id.value());
    field_data->set_renderer_id(field_renderer_id);
    field_data->set_form_control_ax_id(field_renderer_id.value());
  } else {
    field_data->set_renderer_id(FieldRendererId());
    field_data->set_form_control_ax_id(0);
  }

  // Optional fields.
  if (const std::string* name_attribute = field.FindString("name_attribute")) {
    field_data->set_name_attribute(base::UTF8ToUTF16(*name_attribute));
  }
  if (const std::string* id_attribute = field.FindString("id_attribute")) {
    field_data->set_id_attribute(base::UTF8ToUTF16(*id_attribute));
  }
  if (const std::string* label = field.FindString("label")) {
    field_data->set_label(base::UTF8ToUTF16(*label));
  }
  if (const std::string* value = field.FindString("value")) {
    field_data->set_value(base::UTF8ToUTF16(*value));
  }
  field_data->set_is_autofilled_according_to_renderer(
      field.FindBool("is_autofilled")
          .value_or(field_data->is_autofilled_according_to_renderer()));

  if (const std::string* autocomplete_attribute =
          field.FindString("autocomplete_attribute")) {
    field_data->set_autocomplete_attribute(*autocomplete_attribute);
  }
  if (std::optional<double> max_length = field.FindDouble("max_length")) {
    field_data->set_max_length(
        *max_length >= 0 && *max_length <= FormFieldData::kDefaultMaxLength
            ? static_cast<uint64_t>(*max_length)
            : FormFieldData::kDefaultMaxLength);
  }
  field_data->set_parsed_autocomplete(
      ParseAutocompleteAttribute(field_data->autocomplete_attribute()));

  field_data->set_is_focusable(
      field.FindBool("is_focusable").value_or(field_data->is_focusable()));
  field_data->set_is_visible(field_data->is_focusable());
  field_data->set_should_autocomplete(
      field.FindBool("should_autocomplete")
          .value_or(field_data->should_autocomplete()));

  if (const std::string* pattern_attribute =
          field.FindString("pattern_attribute")) {
    field_data->set_pattern(base::UTF8ToUTF16(*pattern_attribute));
  }

  if (const std::string* placeholder_attribute =
          field.FindString("placeholder_attribute")) {
    field_data->set_placeholder(base::UTF8ToUTF16(*placeholder_attribute));
  }

  if (const std::string* aria_label = field.FindString("aria_label")) {
    field_data->set_aria_label(base::UTF8ToUTF16(*aria_label));
  }
  if (const std::string* aria_description =
          field.FindString("aria_description")) {
    field_data->set_aria_description(base::UTF8ToUTF16(*aria_description));
  }

  // RoleAttribute::kOther is the default value. The only other value as of this
  // writing is RoleAttribute::kPresentation.
  std::optional<int> role = field.FindInt("role");
  if (role &&
      *role == static_cast<int>(FormFieldData::RoleAttribute::kPresentation)) {
    field_data->set_role(FormFieldData::RoleAttribute::kPresentation);
  }

  // TODO(crbug.com/40391162): Extract |text_direction|.

  // Load option values where present.
  const base::ListValue* option_values = field.FindList("option_values");
  const base::ListValue* option_texts = field.FindList("option_texts");
  if (option_values && option_texts) {
    if (option_values->size() != option_texts->size()) {
      return false;
    }
    std::vector<SelectOption> options;
    auto value_it = option_values->begin();
    auto text_it = option_texts->begin();
    while (value_it != option_values->end() && text_it != option_texts->end()) {
      if (value_it->is_string() && text_it->is_string()) {
        options.push_back({.value = base::UTF8ToUTF16(value_it->GetString()),
                           .text = base::UTF8ToUTF16(text_it->GetString())});
      }
      ++value_it;
      ++text_it;
    }
    field_data->set_options(std::move(options));
  }

  // Fill user input and properties mask.
  if (field_data_manager.HasFieldData(field_data->renderer_id())) {
    field_data->set_user_input(
        field_data_manager.GetUserInput(field_data->renderer_id()));
    field_data->set_properties_mask(
        field_data_manager.GetFieldPropertiesMask(field_data->renderer_id()));
  }

  return true;
}

JavaScriptResultCallback CreateStringCallback(
    void (^completionHandler)(NSString*)) {
  return CreateStringCallback(base::BindOnce(completionHandler));
}

JavaScriptResultCallback CreateStringCallback(
    base::OnceCallback<void(NSString*)> callback) {
  return base::BindOnce(&ConvertValueToNSString, std::move(callback));
}

JavaScriptResultCallback CreateBoolCallback(void (^completionHandler)(BOOL)) {
  return CreateBoolCallback(base::BindOnce(completionHandler));
}

JavaScriptResultCallback CreateBoolCallback(
    base::OnceCallback<void(BOOL)> callback) {
  return base::BindOnce(&ConvertValueToBool, std::move(callback));
}

void ExecuteJavaScriptFunction(const std::string& name,
                               const base::ListValue& parameters,
                               web::WebFrame* frame,
                               JavaScriptResultCallback callback) {
  __block JavaScriptResultCallback cb = std::move(callback);

  if (!frame) {
    if (!cb.is_null()) {
      std::move(cb).Run(nil);
    }
    return;
  }
  if (!cb.is_null()) {
    bool called = frame->CallJavaScriptFunction(
        name, parameters, base::BindOnce(^(const base::Value* res) {
          std::move(cb).Run(res);
        }),
        kJavaScriptExecutionTimeout);
    if (!called) {
      std::move(cb).Run(nil);
    }
  } else {
    frame->CallJavaScriptFunction(name, parameters);
  }
}

bool ExtractFillingResults(
    NSString* json_string,
    std::map<uint32_t, std::u16string>* filling_results) {
  DCHECK(filling_results);
  std::unique_ptr<base::Value> ids_value = ParseJson(json_string);
  if (!ids_value || !ids_value->is_dict()) {
    return false;
  }

  std::map<uint32_t, std::u16string> results;
  for (const auto [id_string, value] : ids_value->GetDict()) {
    uint32_t id_num = 0;
    if (!base::StringToUint(id_string, &id_num) || !value.is_string()) {
      return false;
    }
    results[id_num] = base::UTF8ToUTF16(value.GetString());
  }
  *filling_results = std::move(results);
  return true;
}

web::WebFramesManager* GetWebFramesManagerForAutofill(
    web::WebState* web_state) {
  CHECK(web_state);
  return web_state->GetWebFramesManager(
      ContentWorldForAutofillJavascriptFeatures());
}

web::WebFramesManager* GetWebFramesManagerForAutofillFrame(
    web::WebState* web_state,
    const std::string& frame_id) {
  if (!web_state || web_state->IsBeingDestroyed() || web_state->IsCrashed() ||
      frame_id.empty()) {
    return nullptr;
  }
  web::WebFramesManager* frames_manager =
      GetWebFramesManagerForAutofill(web_state);
  if (!frames_manager || !frames_manager->GetFrameWithId(frame_id)) {
    return nullptr;
  }
  return frames_manager;
}

std::vector<FrameTokenWithPredecessor> ExtractChildFramesForTest(  // IN-TEST
    const base::DictValue& form,
    size_t num_fields) {
  return ExtractChildFrames(form, num_fields);
}

std::optional<FrameTokenWithPredecessor>
ExtractRemoteFrameTokenForTest(  // IN-TEST
    const base::DictValue& frame_data) {
  return ExtractRemoteFrameToken(frame_data);
}

}  // namespace autofill
