// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/actions/omnibox_action_factory_android.h"

#include <vector>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/lazy_instance.h"
#include "omnibox_action.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/omnibox/browser/jni_headers/OmniboxActionFactory_jni.h"

jni_zero::ScopedJavaGlobalRef<JOmniboxAction> BuildCrossDeviceTabAction(
    JNIEnv* env,
    intptr_t instance,
    const std::u16string& hint,
    const std::u16string& accessibility_hint) {
  return jni_zero::ScopedJavaGlobalRef<JOmniboxAction>(
      OmniboxActionFactoryJni::buildCrossDeviceTabAction(env, instance, hint,
                                                         accessibility_hint));
}

jni_zero::ScopedJavaGlobalRef<JOmniboxAction> BuildOmniboxPedal(
    JNIEnv* env,
    intptr_t instance,
    const std::u16string& hint,
    const std::u16string& accessibility_hint,
    OmniboxPedalId pedal_id) {
  return jni_zero::ScopedJavaGlobalRef<JOmniboxAction>(
      OmniboxActionFactoryJni::buildOmniboxPedal(
          env, instance, hint, accessibility_hint,
          static_cast<int32_t>(pedal_id)));
}

jni_zero::ScopedJavaGlobalRef<JOmniboxAction> BuildSiteSearchAction(
    JNIEnv* env,
    intptr_t instance,
    const std::u16string& hint,
    const std::u16string& accessibility_hint,
    const std::u16string& keyword,
    int starter_pack_id) {
  return jni_zero::ScopedJavaGlobalRef<JOmniboxAction>(
      OmniboxActionFactoryJni::buildSiteSearchAction(
          env, instance, hint, accessibility_hint, keyword, starter_pack_id));
}

jni_zero::ScopedJavaGlobalRef<JOmniboxAction> BuildOmniboxActionInSuggest(
    JNIEnv* env,
    intptr_t instance,
    const std::u16string& hint,
    const std::u16string& accessibility_hint,
    int action_type,
    const std::string& action_uri,
    int tab_id,
    ActionPresentationMode presentation_mode) {
  return jni_zero::ScopedJavaGlobalRef<JOmniboxAction>(
      OmniboxActionFactoryJni::buildActionInSuggest(
          env, instance, hint, accessibility_hint, action_type, action_uri,
          tab_id, static_cast<int>(presentation_mode)));
}

jni_zero::ScopedJavaGlobalRef<JOmniboxAction> BuildOmniboxLensOverlayAction(
    JNIEnv* env,
    intptr_t instance,
    const std::u16string& hint,
    const std::u16string& accessibility_hint) {
  return jni_zero::ScopedJavaGlobalRef<JOmniboxAction>(
      OmniboxActionFactoryJni::buildOmniboxLensOverlayAction(
          env, instance, hint, accessibility_hint));
}

jni_zero::ScopedJavaGlobalRef<JOmniboxAction>
BuildOmniboxContextualSearchFulfillmentAction(
    JNIEnv* env,
    intptr_t instance,
    const std::u16string& hint,
    const std::u16string& accessibility_hint,
    const GURL& fulfillment_url) {
  return jni_zero::ScopedJavaGlobalRef<JOmniboxAction>(
      OmniboxActionFactoryJni::buildOmniboxContextualSearchFulfillmentAction(
          env, instance, hint, accessibility_hint, fulfillment_url));
}

// Convert a vector of OmniboxActions to Java counterpart.
std::vector<jni_zero::ScopedJavaLocalRef<JOmniboxAction>>
ToJavaOmniboxActionsList(
    JNIEnv* env,
    const std::vector<scoped_refptr<OmniboxAction>>& actions) {
  std::vector<jni_zero::ScopedJavaLocalRef<JOmniboxAction>> ret;

  for (const auto& action : actions) {
    auto jobj = action->GetOrCreateJavaObject(env);
    if (jobj) {
      ret.emplace_back(std::move(jobj));
    }
  }

  // Return only after all actions are created to capture cases where some
  // actions were found, but none was applicable to Android.
  return ret;
}

DEFINE_JNI(OmniboxActionFactory)
