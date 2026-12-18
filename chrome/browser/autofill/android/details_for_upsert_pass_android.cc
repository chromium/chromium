// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autofill/android/details_for_upsert_pass_android.h"

#include "base/android/jni_array.h"
#include "components/autofill/android/payments/legal_message_line_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/autofill/android/main_autofill_jni_headers/DetailsForUpsertPass_jni.h"

namespace jni_zero {

ScopedJavaLocalRef<JDetailsForUpsertPass>
ToJniTrait<JDetailsForUpsertPass,
           autofill::WalletPassAccessManager::GetDetailsForUpsertPassResponse>::
    Convert(JNIEnv* env,
            const autofill::WalletPassAccessManager::
                GetDetailsForUpsertPassResponse& response) {
  return autofill::Java_DetailsForUpsertPass_Constructor(
      env, response.legal_message_lines,
      base::android::ToJavaByteArray(env, response.legal_message_token));
}

}  // namespace jni_zero
