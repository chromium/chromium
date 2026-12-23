// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_FEED_ANDROID_JNI_TRANSLATION_H_
#define CHROME_BROWSER_FEED_ANDROID_JNI_TRANSLATION_H_

#include <jni.h>
#include <stdint.h>

#include "components/feed/core/v2/public/logging_parameters.h"
#include "third_party/jni_zero/jni_zero.h"

// JNI <-> C++ translation functions needed in multiple cc files.
namespace feed {
namespace android {

LoggingParameters ToNativeLoggingParameters(
    JNIEnv* env,
    jni_zero::JavaRef<JArray<int8_t>> logging_parameters);
}

}  // namespace feed

#endif  // CHROME_BROWSER_FEED_ANDROID_JNI_TRANSLATION_H_
