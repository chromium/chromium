// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/android/jni_string.h"
#include "net/http/http_util.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "net/net_jni_headers/HttpUtil_jni.h"

using base::android::ConvertJavaStringToUTF8;
using jni_zero::JavaRef;

namespace net {

static bool JNI_HttpUtil_IsAllowedHeader(JNIEnv* env,
                                         JavaRef<jstring> j_header_name,
                                         JavaRef<jstring> j_header_value) {
  std::string header_name(ConvertJavaStringToUTF8(env, j_header_name));
  std::string header_value(ConvertJavaStringToUTF8(env, j_header_value));

  return HttpUtil::IsValidHeaderName(header_name) &&
         HttpUtil::IsSafeHeader(header_name, header_value) &&
         HttpUtil::IsValidHeaderValue(header_value);
}

}  // namespace net

DEFINE_JNI(HttpUtil)
