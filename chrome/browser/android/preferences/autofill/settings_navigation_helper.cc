// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/preferences/autofill/settings_navigation_helper.h"

#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/SettingsNavigationHelper_jni.h"

namespace autofill {

void ShowAutofillProfileSettings(content::WebContents* web_contents) {
  Java_SettingsNavigationHelper_showAutofillProfileSettings(
      jni_zero::AttachCurrentThread(), web_contents->GetJavaWebContents());
}

void ShowAutofillCreditCardSettings(content::WebContents* web_contents) {
  Java_SettingsNavigationHelper_showAutofillCreditCardSettings(
      jni_zero::AttachCurrentThread(), web_contents->GetJavaWebContents());
}

void ShowAutofillIdentityDocsSettings(content::WebContents* web_contents) {
  Java_SettingsNavigationHelper_showAutofillIdentityDocsSettings(
      jni_zero::AttachCurrentThread(), web_contents->GetJavaWebContents());
}

void ShowAutofillTravelSettings(content::WebContents* web_contents) {
  Java_SettingsNavigationHelper_showAutofillTravelSettings(
      jni_zero::AttachCurrentThread(), web_contents->GetJavaWebContents());
}

void ShowAutofillShoppingSettings(content::WebContents* web_contents) {
  Java_SettingsNavigationHelper_showAutofillShoppingSettings(
      jni_zero::AttachCurrentThread(), web_contents->GetJavaWebContents());
}

void ShowAutofillPersonalContextSettings(content::WebContents* web_contents) {
  Java_SettingsNavigationHelper_showAutofillPersonalContextSettings(
      jni_zero::AttachCurrentThread(), web_contents->GetJavaWebContents());
}

void ShowAutofillSettingsPage(content::WebContents* web_contents) {
  Java_SettingsNavigationHelper_showAutofillSettings(
      jni_zero::AttachCurrentThread(), web_contents->GetJavaWebContents());
}

}  // namespace autofill

DEFINE_JNI(SettingsNavigationHelper)
