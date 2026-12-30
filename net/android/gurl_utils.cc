// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/android/jni_string.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "net/net_jni_headers/GURLUtils_jni.h"

namespace net {

static std::string JNI_GURLUtils_GetOrigin(const std::u16string& url) {
  GURL host(url);

  return host.DeprecatedGetOriginAsURL().spec();
}

}  // namespace net

DEFINE_JNI(GURLUtils)
