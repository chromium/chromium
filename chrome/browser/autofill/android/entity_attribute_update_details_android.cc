// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autofill/android/entity_attribute_update_details_android.h"

#include <utility>

#include "base/android/jni_string.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/autofill/android/jni_headers/EntityAttributeUpdateDetails_jni.h"

namespace jni_zero {

ScopedJavaLocalRef<JEntityAttributeUpdateDetails>
ToJniTrait<JEntityAttributeUpdateDetails,
           autofill::EntityAttributeUpdateDetails>::
    Convert(JNIEnv* env,
            const autofill::EntityAttributeUpdateDetails& details) {
  return EntityAttributeUpdateDetailsJni::New(
      env, details.attribute_name(), details.attribute_value(),
      details.old_attribute_value().value_or(u""),
      std::to_underlying(details.update_type()));
}

}  // namespace jni_zero
