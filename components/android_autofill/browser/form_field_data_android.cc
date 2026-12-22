// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/android_autofill/browser/form_field_data_android.h"

#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "components/android_autofill/browser/android_autofill_bridge_factory.h"
#include "components/android_autofill/browser/form_field_data_android_bridge.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/common/autofill_util.h"
#include "components/autofill/core/common/form_field_data.h"

namespace autofill {

using jni_zero::ScopedJavaLocalRef;

FormFieldDataAndroid::FieldTypes::FieldTypes() = default;

FormFieldDataAndroid::FieldTypes::FieldTypes(FieldType type)
    : heuristic_type(type),
      server_type(type),
      overall_type(FieldTypeToStringView(type)),
      server_predictions({type}) {}

FormFieldDataAndroid::FieldTypes::FieldTypes(
    FieldType heuristic_type,
    FieldType server_type,
    std::string_view overall_type,
    std::vector<FieldType> server_predictions)
    : heuristic_type(heuristic_type),
      server_type(server_type),
      overall_type(overall_type),
      server_predictions(std::move(server_predictions)) {}

FormFieldDataAndroid::FieldTypes::FieldTypes(FieldTypes&&) = default;

FormFieldDataAndroid::FieldTypes& FormFieldDataAndroid::FieldTypes::operator=(
    FieldTypes&&) = default;

FormFieldDataAndroid::FieldTypes::~FieldTypes() = default;

bool FormFieldDataAndroid::FieldTypes::operator==(FieldType type) const {
  return heuristic_type == type && server_type == type &&
         overall_type == FieldTypeToStringView(type) &&
         server_predictions.size() == 1 && server_predictions[0] == type;
}

// static
bool FormFieldDataAndroid::IsStateOrCountryField(
    const FormFieldData& field,
    const FieldTypes& field_types) {
  if (!field_types.overall_type.empty()) {
    return field_types.overall_type ==
               FieldTypeToStringView(ADDRESS_HOME_STATE) ||
           field_types.overall_type ==
               FieldTypeToStringView(ADDRESS_HOME_COUNTRY) ||
           field_types.overall_type ==
               FieldTypeToStringView(HtmlFieldType::kAddressLevel1) ||
           field_types.overall_type ==
               FieldTypeToStringView(HtmlFieldType::kCountryCode) ||
           field_types.overall_type ==
               FieldTypeToStringView(HtmlFieldType::kCountryName);
  }
  if (!field.parsed_autocomplete().has_value()) {
    return false;
  }
  FieldType autocomplete_type = HtmlFieldTypeToBestCorrespondingFieldType(
      field.parsed_autocomplete()->field_type);
  return autocomplete_type == ADDRESS_HOME_STATE ||
         autocomplete_type == ADDRESS_HOME_COUNTRY;
}

FormFieldDataAndroid::FormFieldDataAndroid(FormFieldData* field)
    : bridge_(AndroidAutofillBridgeFactory::GetInstance()
                  .CreateFormFieldDataAndroidBridge()),
      field_(*field) {
  field_types_.heuristic_type = UNKNOWN_TYPE;
}

FormFieldDataAndroid::~FormFieldDataAndroid() = default;

ScopedJavaLocalRef<JFormFieldData> FormFieldDataAndroid::GetJavaPeer() {
  return bridge_->GetOrCreateJavaPeer(*field_, field_types_);
}

void FormFieldDataAndroid::UpdateFromJava() {
  bridge_->UpdateFieldFromJava(*field_);
}

void FormFieldDataAndroid::OnFormFieldDidChange(std::u16string_view value) {
  field_->set_value(std::u16string(value));
  field_->set_is_autofilled_according_to_renderer(false);
  bridge_->UpdateValue(value);
}

void FormFieldDataAndroid::OnFormFieldVisibilityDidChange(
    const FormFieldData& field) {
  field_->set_is_focusable(field.is_focusable());
  field_->set_role(field.role());
  CHECK_EQ(field_->is_focusable(), field.is_focusable());
  bridge_->UpdateFocusable(field_->is_focusable());
}

bool FormFieldDataAndroid::SimilarFieldAs(const FormFieldData& field) const {
  auto SimilarityTuple = [](const FormFieldData& f) {
    return std::tuple_cat(
        std::tie(f.host_frame(), f.name(), f.name_attribute(),
                 f.id_attribute()),
        std::make_tuple(f.renderer_id(), f.form_control_type()));
  };

  // For Android Autofill, labels are considered similar if they meet one of the
  // following two conditions:
  // 1. The labels have the same value.
  // 2. The labels were inferred from the same type of source and that source
  //    was not `LabelSource::kLabelTag`.
  auto LabelsAreSimilar = [](const FormFieldData& f1, const FormFieldData& f2) {
    return f1.label() == f2.label() ||
           (f1.label_source() != FormFieldData::LabelSource::kLabelTag &&
            f1.label_source() == f2.label_source());
  };

  return SimilarityTuple(*field_) == SimilarityTuple(field) &&
         LabelsAreSimilar(*field_, field);
}

void FormFieldDataAndroid::UpdateFieldTypes(FieldTypes field_types) {
  field_types_ = std::move(field_types);
  bridge_->UpdateFieldTypes(field_types_);
}

}  // namespace autofill
