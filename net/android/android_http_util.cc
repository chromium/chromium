// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/android/jni_string.h"
#include "net/http/http_util.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "net/net_jni_headers/HttpUtil_jni.h"

namespace net {

static bool JNI_HttpUtil_IsAllowedHeader(const std::string& header_name,
                                         const std::string& header_value) {
  return HttpUtil::IsValidHeaderName(header_name) &&
         HttpUtil::IsSafeHeader(header_name, header_value) &&
         HttpUtil::IsValidHeaderValue(header_value);
}

}  // namespace net

DEFINE_JNI(HttpUtil)
