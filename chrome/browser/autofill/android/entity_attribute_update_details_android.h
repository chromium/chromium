// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AUTOFILL_ANDROID_ENTITY_ATTRIBUTE_UPDATE_DETAILS_ANDROID_H_
#define CHROME_BROWSER_AUTOFILL_ANDROID_ENTITY_ATTRIBUTE_UPDATE_DETAILS_ANDROID_H_

#include "chrome/browser/autofill/android/jni_headers/EntityAttributeUpdateDetails_shared_jni.h"
#include "components/autofill/core/browser/ui/autofill_ai/entity_attribute_update_details.h"
#include "third_party/jni_zero/jni_zero.h"

namespace jni_zero {

template <>
struct ToJniTrait<JEntityAttributeUpdateDetails,
                  autofill::EntityAttributeUpdateDetails> {
  static ScopedJavaLocalRef<JEntityAttributeUpdateDetails> Convert(
      JNIEnv* env,
      const autofill::EntityAttributeUpdateDetails& details);
};

}  // namespace jni_zero

#endif  // CHROME_BROWSER_AUTOFILL_ANDROID_ENTITY_ATTRIBUTE_UPDATE_DETAILS_ANDROID_H_
