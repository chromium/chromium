// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/android/payments/legal_message_line_android.h"

#include "base/android/jni_string.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/autofill/android/payments_jni_headers/LegalMessageLine_jni.h"

namespace jni_zero {

ScopedJavaLocalRef<JLegalMessageLine_Link>
ToJniTrait<JLegalMessageLine_Link, autofill::LegalMessageLine::Link>::Convert(
    JNIEnv* env,
    const autofill::LegalMessageLine::Link& link) {
  return LegalMessageLine_LinkJni::New(env, link.range.start(),
                                       link.range.end(), link.url.spec());
}

ScopedJavaLocalRef<JLegalMessageLine>
ToJniTrait<JLegalMessageLine, autofill::LegalMessageLine>::Convert(
    JNIEnv* env,
    const autofill::LegalMessageLine& legal_message_line) {
  return LegalMessageLineJni::New(env, legal_message_line.text(),
                                  legal_message_line.links());
}

}  // namespace jni_zero
