// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_ANDROID_PAYMENTS_LEGAL_MESSAGE_LINE_ANDROID_H_
#define COMPONENTS_AUTOFILL_ANDROID_PAYMENTS_LEGAL_MESSAGE_LINE_ANDROID_H_

#include <jni.h>

#include "base/android/scoped_java_ref.h"
#include "components/autofill/android/payments_jni_headers/LegalMessageLine_shared_jni.h"
#include "components/autofill/core/browser/payments/legal_message_line.h"
#include "third_party/jni_zero/jni_zero.h"

namespace jni_zero {

template <>
struct ToJniTrait<JLegalMessageLine_Link, autofill::LegalMessageLine::Link> {
  static ScopedJavaLocalRef<JLegalMessageLine_Link> Convert(
      JNIEnv* env,
      const autofill::LegalMessageLine::Link& link);
};

template <>
struct ToJniTrait<JLegalMessageLine, autofill::LegalMessageLine> {
  static ScopedJavaLocalRef<JLegalMessageLine> Convert(
      JNIEnv* env,
      const autofill::LegalMessageLine& legal_message_line);
};

}  // namespace jni_zero

#endif  // COMPONENTS_AUTOFILL_ANDROID_PAYMENTS_LEGAL_MESSAGE_LINE_ANDROID_H_
