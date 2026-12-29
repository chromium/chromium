// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/android_autofill/browser/android_autofill_provider_bridge_impl.h"

#include <string>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/containers/span.h"
#include "base/memory/raw_ref.h"
#include "components/android_autofill/browser/android_autofill_provider.h"
#include "components/android_autofill/browser/form_data_android.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/geometry/rect_f.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/android_autofill/browser/jni_headers/AutofillProvider_jni.h"

namespace autofill {

using base::android::ToJavaArrayOfStrings;
using base::android::ToJavaIntArray;
using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

static void JNI_AutofillProvider_Init(JNIEnv* env,
                                      JavaRef<JAutofillProvider> jcaller,
                                      JavaRef<JWebContents> jweb_contents) {
  auto* web_contents = content::WebContents::FromJavaWebContents(jweb_contents);
  DCHECK(web_contents);

  AndroidAutofillProvider::CreateForWebContents(web_contents);
  AndroidAutofillProvider::FromWebContents(web_contents)
      ->AttachToJavaAutofillProvider(env, jcaller);
}

AndroidAutofillProviderBridgeImpl::AndroidAutofillProviderBridgeImpl(
    Delegate* delegate)
    : delegate_(*delegate) {}

AndroidAutofillProviderBridgeImpl::~AndroidAutofillProviderBridgeImpl() {
  JNIEnv* env = AttachCurrentThread();
  if (ScopedJavaLocalRef<JAutofillProvider> obj = java_ref_.get(env);
      !obj.is_null()) {
    obj->setNativeAutofillProvider(env, 0);
  }
}

void AndroidAutofillProviderBridgeImpl::AttachToJavaAutofillProvider(
    JNIEnv* env,
    JavaRef<JAutofillProvider> jcaller) {
  DCHECK(java_ref_.get(env).is_null());
  java_ref_ =
      jni_zero::ScopedJavaGlobalWeakRef<JAutofillProvider>(env, jcaller);

  ScopedJavaLocalRef<JAutofillProvider> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }
  obj->setNativeAutofillProvider(env, reinterpret_cast<intptr_t>(this));
}

void AndroidAutofillProviderBridgeImpl::SendPrefillRequest(
    FormDataAndroid& form) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAutofillProvider> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }
  obj->sendPrefillRequest(env, form.GetJavaPeer());
}

void AndroidAutofillProviderBridgeImpl::StartAutofillSession(
    FormDataAndroid& form,
    const FieldInfo& field,
    bool has_server_predictions) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAutofillProvider> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }
  obj->startAutofillSession(
      env, form.GetJavaPeer(), field.index, field.bounds.x(), field.bounds.y(),
      field.bounds.width(), field.bounds.height(), has_server_predictions);
}

void AndroidAutofillProviderBridgeImpl::OnServerPredictionsAvailable() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAutofillProvider> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }
  obj->onServerPredictionsAvailable(env);
}

void AndroidAutofillProviderBridgeImpl::OnFocusChanged(
    const std::optional<FieldInfo>& field) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAutofillProvider> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }

  if (field) {
    obj->onFocusChanged(env, /*focusOnForm=*/true, field->index,
                        field->bounds.x(), field->bounds.y(),
                        field->bounds.width(), field->bounds.height());
  } else {
    obj->onFocusChanged(env, /*focusOnForm=*/false, 0, 0, 0, 0, 0);
  }
}

void AndroidAutofillProviderBridgeImpl::ShowDatalistPopup(
    base::span<const SelectOption> options,
    const gfx::RectF& bounds,
    bool is_rtl) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAutofillProvider> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }

  std::vector<std::u16string> values;
  std::vector<std::u16string> labels;
  values.reserve(options.size());
  labels.reserve(options.size());
  for (const SelectOption& option : options) {
    values.push_back(option.value);
    labels.push_back(option.text);
  }

  obj->showDatalistPopup(env, ToJavaArrayOfStrings(env, values),
                         ToJavaArrayOfStrings(env, labels), bounds.x(),
                         bounds.y(), bounds.width(), bounds.height(), is_rtl);
}

void AndroidAutofillProviderBridgeImpl::HideDatalistPopup() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAutofillProvider> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }

  obj->hideDatalistPopup(env);
}

void AndroidAutofillProviderBridgeImpl::OnFormFieldDidChange(
    const FieldInfo& field) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAutofillProvider> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }

  obj->onFormFieldDidChange(env, field.index, field.bounds.x(),
                            field.bounds.y(), field.bounds.width(),
                            field.bounds.height());
}

void AndroidAutofillProviderBridgeImpl::OnFormFieldVisibilitiesDidChange(
    base::span<const int> indices) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAutofillProvider> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }

  obj->onFormFieldVisibilitiesDidChange(env, ToJavaIntArray(env, indices));
}

void AndroidAutofillProviderBridgeImpl::OnFormSubmitted(
    mojom::SubmissionSource submission_source) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAutofillProvider> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }

  obj->onFormSubmitted(env, static_cast<int>(submission_source));
}

void AndroidAutofillProviderBridgeImpl::OnDidAutofillForm() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAutofillProvider> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }

  obj->onDidAutofillForm(env);
}

void AndroidAutofillProviderBridgeImpl::CancelSession() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAutofillProvider> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }

  obj->cancelSession(env);
}

void AndroidAutofillProviderBridgeImpl::Reset() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAutofillProvider> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return;
  }

  obj->reset(env);
}

bool AndroidAutofillProviderBridgeImpl::IsAutofillDisabled() const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAutofillProvider> obj = java_ref_.get(env);
  if (obj.is_null()) {
    return true;
  }

  return obj->isAutofillDisabled(env);
}

void AndroidAutofillProviderBridgeImpl::DetachFromJavaAutofillProvider() {
  java_ref_.reset();
}

bool AndroidAutofillProviderBridgeImpl::HasPasskeyRequest() {
  return delegate_->HasPasskeyRequest();
}

void AndroidAutofillProviderBridgeImpl::OnAutofillAvailable() {
  delegate_->OnAutofillAvailable();
}

void AndroidAutofillProviderBridgeImpl::OnAcceptDataListSuggestion(
    std::u16string value) {
  delegate_->OnAcceptDatalistSuggestion(value);
}

void AndroidAutofillProviderBridgeImpl::SetAnchorViewRect(
    JavaRef<JView> anchor_view,
    float x,
    float y,
    float width,
    float height) {
  delegate_->SetAnchorViewRect(anchor_view, gfx::RectF(x, y, width, height));
}

void AndroidAutofillProviderBridgeImpl::OnShowBottomSheetResult(
    bool is_shown,
    bool provided_autofill_structure) {
  delegate_->OnShowBottomSheetResult(is_shown, provided_autofill_structure);
}

void AndroidAutofillProviderBridgeImpl::OnDidShowSuggestions() {
  delegate_->OnDidShowSuggestions();
}

void AndroidAutofillProviderBridgeImpl::OnTriggerPasskeyRequest() {
  delegate_->OnTriggerPasskeyRequest();
}

void AndroidAutofillProviderBridgeImpl::OnSessionEndedByContextSwitch() {
  delegate_->OnSessionEndedByContextSwitch();
}

}  // namespace autofill

DEFINE_JNI(AutofillProvider)
