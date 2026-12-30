// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/android_autofill/browser/form_field_data_android_bridge_impl.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/android/jni_string.h"
#include "base/containers/to_vector.h"
#include "components/android_autofill/browser/select_option_android.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/common/autofill_util.h"
#include "components/autofill/core/common/form_field_data.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/android_autofill/browser/jni_headers/FormFieldData_jni.h"

namespace autofill {

namespace {

using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

// Converts the `FieldType`s to strings. Returns `std::nullopt` (Java null) if
// `server_predictions` is empty because external AutofillHintsService clients
// check `ViewType.getServerPredictions() != null`.
std::optional<std::vector<std::string_view>> ToPredictionStrings(
    const std::vector<FieldType>& server_predictions) {
  if (server_predictions.empty()) {
    return std::nullopt;
  }
  return base::ToVector(server_predictions,
                        [](FieldType p) { return FieldTypeToStringView(p); });
}

}  // namespace

FormFieldDataAndroidBridgeImpl::FormFieldDataAndroidBridgeImpl() = default;

FormFieldDataAndroidBridgeImpl::~FormFieldDataAndroidBridgeImpl() = default;

ScopedJavaLocalRef<JFormFieldData>
FormFieldDataAndroidBridgeImpl::GetOrCreateJavaPeer(
    const FormFieldData& field,
    const FormFieldDataAndroid::FieldTypes& field_types) {
  JNIEnv* env = AttachCurrentThread();
  if (ScopedJavaLocalRef<JFormFieldData> obj = java_ref_.get(env);
      !obj.is_null()) {
    return obj;
  }

  ScopedJavaLocalRef<JFormFieldData> obj =
      FormFieldDataJni::createFormFieldData(
          env, field.name(), field.label(), field.value(),
          field.autocomplete_attribute(), field.should_autocomplete(),
          field.placeholder(),
          FormControlTypeToString(field.form_control_type()),
          field.id_attribute(), field.options(), field.max_length(),
          // Pass "" for UNKNOWN_TYPE to match FormFieldData's non-null
          // mHeuristicType; all Java readers treat "" and null identically.
          /*heuristicType=*/field_types.heuristic_type == UNKNOWN_TYPE
              ? std::string_view()
              : FieldTypeToStringView(field_types.heuristic_type),
          FieldTypeToStringView(field_types.server_type),
          field_types.overall_type,
          ToPredictionStrings(field_types.server_predictions),
          field.bounds().x(), field.bounds().y(), field.bounds().right(),
          field.bounds().bottom(), field.datalist_options(),
          field.is_focusable(), field.is_visible(),
          field.is_autofilled_according_to_renderer(),
          FormFieldDataAndroid::IsStateOrCountryField(field, field_types),
          field.origin().Serialize());
  java_ref_ = jni_zero::ScopedJavaGlobalWeakRef<JFormFieldData>(env, obj);
  return obj;
}

void FormFieldDataAndroidBridgeImpl::UpdateFieldFromJava(FormFieldData& field) {
  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<JFormFieldData> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }

  // This is an abuse of naming. `is_autofilled_according_to_renderer` is being
  // set here so that the form is sent to the renderer and the renderer is able
  // to fill them and update the background accordingly.
  field.set_is_autofilled_according_to_renderer(obj->isAutofilled(env));
  field.set_value(obj->getValue(env));
}

void FormFieldDataAndroidBridgeImpl::UpdateFieldTypes(
    const FormFieldDataAndroid::FieldTypes& field_types) {
  // TODO(crbug.com/40929724): Investigate why heuristic type is not updated.
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JFormFieldData> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }

  obj->updateFieldTypes(env, FieldTypeToStringView(field_types.server_type),
                        field_types.overall_type,
                        ToPredictionStrings(field_types.server_predictions));
}

void FormFieldDataAndroidBridgeImpl::UpdateValue(std::u16string_view value) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JFormFieldData> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }

  obj->updateValue(env, value);
}

void FormFieldDataAndroidBridgeImpl::UpdateFocusable(bool visible) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JFormFieldData> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }

  obj->updateFocusable(env, visible);
}

}  // namespace autofill

DEFINE_JNI(FormFieldData)
