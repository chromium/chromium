// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string.h>

#include <optional>
#include <string>
#include <string_view>

#include "base/android/jni_string.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/url_canon_internal.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "url/url_jni_headers/IDNStringUtil_jni.h"

namespace url {

// This uses the JDK's conversion function, which uses IDNA 2003, unlike the
// ICU implementation.
bool IDNToASCII(std::u16string_view src, CanonOutputW* output) {
  DCHECK_EQ(0u, output->length());  // Output buffer is assumed empty.

  JNIEnv* env = jni_zero::AttachCurrentThread();
  std::optional<std::u16string> utf16_result =
      IDNStringUtilJni::nativeIdnToASCII(env, src);
  // std::nullopt (Java null) indicates failure.
  if (!utf16_result) {
    return false;
  }

  output->Append(*utf16_result);
  return true;
}

}  // namespace url

DEFINE_JNI(IDNStringUtil)
