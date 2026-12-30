// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/common/aw_resource.h"

#include "base/android/jni_string.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "android_webview/common_jni/AwResource_jni.h"

namespace android_webview {
namespace AwResource {

std::vector<std::string> GetConfigKeySystemUuidMapping() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return AwResourceJni::getConfigKeySystemUuidMapping(env);
}

}  // namespace AwResource
}  // namespace android_webview

DEFINE_JNI(AwResource)
