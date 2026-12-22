// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/ui/addresses/android/autofill_address_ui_component_android.h"

#include <string>
#include <utility>

#include "base/android/jni_string.h"
#include "components/autofill/android/main_autofill_jni_headers/AutofillAddressUiComponent_jni.h"

namespace autofill {

AutofillAddressUiComponentAndroid::AutofillAddressUiComponentAndroid(
    FieldType field_type,
    std::string label,
    bool is_required,
    bool is_full_line)
    : field_type(field_type),
      label(std::move(label)),
      is_required(is_required),
      is_full_line(is_full_line) {}

jni_zero::ScopedJavaLocalRef<JAutofillAddressUiComponent>
AutofillAddressUiComponentAndroid::Create(
    JNIEnv* env,
    const AutofillAddressUiComponentAndroid& component) {
  return AutofillAddressUiComponentJni::New(
      env, component.field_type, component.label, component.is_required,
      component.is_full_line);
}

AutofillAddressUiComponentAndroid
AutofillAddressUiComponentAndroid::FromJavaAutofillAddressUiComponent(
    JNIEnv* env,
    jni_zero::JavaRef<JAutofillAddressUiComponent> j_component) {
  FieldType field_type =
      ToSafeFieldType(j_component->getFieldType(env)).value_or(UNKNOWN_TYPE);
  std::string label = j_component->getLabel(env);
  bool is_required = j_component->isRequired(env);
  bool is_full_line = j_component->isFullLine(env);
  return AutofillAddressUiComponentAndroid(field_type, std::move(label),
                                           is_required, is_full_line);
}

}  // namespace autofill

DEFINE_JNI(AutofillAddressUiComponent)
