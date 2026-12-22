// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_distiller/core/distilled_page_prefs_android.h"

#include <jni.h>

#include "components/web_distiller/core/distilled_page_prefs.h"
#include "components/web_distiller/core/web_distiller_service.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/web_distiller/core/android/jni_headers/DistilledPagePrefs_jni.h"

using jni_zero::JavaRef;

namespace web_distiller {

namespace android {

DistilledPagePrefsAndroid::DistilledPagePrefsAndroid(
    JavaRef<JDistilledPagePrefs> obj,
    DistilledPagePrefs* distilled_page_prefs_ptr)
    : distilled_page_prefs_(distilled_page_prefs_ptr) {}

DistilledPagePrefsAndroid::~DistilledPagePrefsAndroid() = default;

void DistilledPagePrefsAndroid::Destroy() {
  delete this;
}

void DistilledPagePrefsAndroid::SetFontFamily(int32_t font_family) {
  distilled_page_prefs_->SetFontFamily(
      static_cast<mojom::FontFamily>(font_family));
}

int32_t DistilledPagePrefsAndroid::GetFontFamily() {
  return (int)distilled_page_prefs_->GetFontFamily();
}

void DistilledPagePrefsAndroid::SetUserPrefTheme(int32_t theme) {
  distilled_page_prefs_->SetUserPrefTheme(static_cast<mojom::Theme>(theme));
}

void DistilledPagePrefsAndroid::SetDefaultTheme(int32_t theme) {
  distilled_page_prefs_->SetDefaultTheme(static_cast<mojom::Theme>(theme));
}

int32_t DistilledPagePrefsAndroid::GetTheme() {
  return (int)distilled_page_prefs_->GetTheme();
}

void DistilledPagePrefsAndroid::SetUserPrefFontScaling(float scaling) {
  distilled_page_prefs_->SetUserPrefFontScaling(scaling);
}

void DistilledPagePrefsAndroid::SetDefaultFontScaling(float scaling) {
  distilled_page_prefs_->SetDefaultFontScaling(scaling);
}

float DistilledPagePrefsAndroid::GetFontScaling() {
  return distilled_page_prefs_->GetFontScaling();
}

void DistilledPagePrefsAndroid::SetLinksEnabled(bool enabled) {
  distilled_page_prefs_->SetLinksEnabled(enabled);
}

bool DistilledPagePrefsAndroid::GetLinksEnabled() {
  return distilled_page_prefs_->GetLinksEnabled();
}

static int64_t JNI_DistilledPagePrefs_Init(JavaRef<JDistilledPagePrefs> obj,
                                           int64_t distilled_page_prefs_ptr) {
  DistilledPagePrefs* distilled_page_prefs =
      reinterpret_cast<DistilledPagePrefs*>(distilled_page_prefs_ptr);
  DistilledPagePrefsAndroid* distilled_page_prefs_android =
      new DistilledPagePrefsAndroid(obj, distilled_page_prefs);
  return reinterpret_cast<intptr_t>(distilled_page_prefs_android);
}

void DistilledPagePrefsAndroid::AddObserver(
    DistilledPagePrefsObserverAndroid* observer) {
  distilled_page_prefs_->AddObserver(observer);
}

void DistilledPagePrefsAndroid::RemoveObserver(
    DistilledPagePrefsObserverAndroid* observer) {
  distilled_page_prefs_->RemoveObserver(observer);
}

DistilledPagePrefsObserverAndroid::DistilledPagePrefsObserverAndroid(
    JavaRef<JDistilledPagePrefs_DistilledPagePrefsObserverWrapper> obj)
    : java_ref_(obj) {}

DistilledPagePrefsObserverAndroid::~DistilledPagePrefsObserverAndroid() =
    default;

void DistilledPagePrefsObserverAndroid::OnChangeFontFamily(
    mojom::FontFamily new_font_family) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_ref_->onChangeFontFamily(env, (int)new_font_family);
}

void DistilledPagePrefsObserverAndroid::OnChangeTheme(
    mojom::Theme new_theme,
    ThemeSettingsUpdateSource source) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_ref_->onChangeTheme(env, (int)new_theme);
}

void DistilledPagePrefsObserverAndroid::OnChangeFontScaling(float scaling) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_ref_->onChangeFontScaling(env, scaling);
}

void DistilledPagePrefsObserverAndroid::OnChangeLinksEnabled(bool enabled) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_ref_->onChangeLinksEnabled(env, enabled);
}

static jni_zero::JniUniquePtr<DistilledPagePrefsObserverAndroid>
JNI_DistilledPagePrefs_InitObserverAndroid(
    JavaRef<JDistilledPagePrefs_DistilledPagePrefsObserverWrapper> obj) {
  return jni_zero::MakeUnique<DistilledPagePrefsObserverAndroid>(obj);
}

}  // namespace android

}  // namespace web_distiller

DEFINE_JNI(DistilledPagePrefs)
