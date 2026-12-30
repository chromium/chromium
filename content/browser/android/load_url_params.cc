// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/android/jni_string.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/common/url_constants.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "content/public/android/content_jni_headers/LoadUrlParams_jni.h"

namespace content {

static bool JNI_LoadUrlParams_IsDataScheme(const std::string& url) {
  return GURL(url).SchemeIs(url::kDataScheme);
}

}  // namespace content

DEFINE_JNI(LoadUrlParams)
