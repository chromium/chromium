// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_FACILITATED_PAYMENTS_ANDROID_SECURE_PAYLOAD_ANDROID_H_
#define COMPONENTS_FACILITATED_PAYMENTS_ANDROID_SECURE_PAYLOAD_ANDROID_H_

#include "components/facilitated_payments/android/java/jni_headers/SecurePayload_shared_jni.h"
#include "components/facilitated_payments/core/browser/model/secure_payload.h"
#include "third_party/jni_zero/jni_zero.h"

namespace payments::facilitated {

jni_zero::ScopedJavaLocalRef<JSecurePayload> ConvertSecurePayloadToJavaObject(
    const SecurePayload& secure_payload);

}  // namespace payments::facilitated

#endif  // COMPONENTS_FACILITATED_PAYMENTS_ANDROID_SECURE_PAYLOAD_ANDROID_H_
