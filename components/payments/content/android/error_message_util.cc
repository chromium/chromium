// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/payments/core/error_message_util.h"

#include <set>
#include <string>

#include "base/android/jni_string.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/payments/content/android/jni_headers/ErrorMessageUtil_jni.h"

namespace payments {
namespace android {

// static
static std::string JNI_ErrorMessageUtil_GetNotSupportedErrorMessage(
    const std::set<std::string>& methods) {
  return GetNotSupportedErrorMessage(methods);
}

}  // namespace android
}  // namespace payments

DEFINE_JNI(ErrorMessageUtil)
