// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OMNIBOX_BROWSER_ACTIONS_OMNIBOX_ACTION_FACTORY_ANDROID_H_
#define COMPONENTS_OMNIBOX_BROWSER_ACTIONS_OMNIBOX_ACTION_FACTORY_ANDROID_H_

#include <vector>

#include "base/android/jni_array.h"
#include "components/omnibox/browser/actions/omnibox_action.h"
#include "components/omnibox/browser/actions/omnibox_pedal_concepts.h"
#include "components/omnibox/browser/jni_headers/OmniboxAction_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

jni_zero::ScopedJavaGlobalRef<JOmniboxAction> BuildCrossDeviceTabAction(
    JNIEnv* env,
    intptr_t instance,
    const std::u16string& hint,
    const std::u16string& accessibility_hint);

jni_zero::ScopedJavaGlobalRef<JOmniboxAction> BuildOmniboxPedal(
    JNIEnv* env,
    intptr_t instance,
    const std::u16string& hint,
    const std::u16string& accessibility_hint,
    OmniboxPedalId pedal_id);

jni_zero::ScopedJavaGlobalRef<JOmniboxAction> BuildSiteSearchAction(
    JNIEnv* env,
    intptr_t instance,
    const std::u16string& hint,
    const std::u16string& accessibility_hint,
    const std::u16string& keyword,
    int starter_pack_id);

jni_zero::ScopedJavaGlobalRef<JOmniboxAction> BuildOmniboxActionInSuggest(
    JNIEnv* env,
    intptr_t instance,
    const std::u16string& hint,
    const std::u16string& accessibility_hint,
    int action_type,
    const std::string& action_uri,
    int tab_id,
    ActionPresentationMode presentation_mode);

jni_zero::ScopedJavaGlobalRef<JOmniboxAction> BuildOmniboxLensOverlayAction(
    JNIEnv* env,
    intptr_t instance,
    const std::u16string& hint,
    const std::u16string& accessibility_hint);

jni_zero::ScopedJavaGlobalRef<JOmniboxAction>
BuildOmniboxContextualSearchFulfillmentAction(
    JNIEnv* env,
    intptr_t instance,
    const std::u16string& hint,
    const std::u16string& accessibility_hint,
    const GURL& fulfillment_url);

std::vector<jni_zero::ScopedJavaLocalRef<JOmniboxAction>>
ToJavaOmniboxActionsList(
    JNIEnv* env,
    const std::vector<scoped_refptr<OmniboxAction>>& actions);

#endif  // COMPONENTS_OMNIBOX_BROWSER_ACTIONS_OMNIBOX_ACTION_FACTORY_ANDROID_H_
