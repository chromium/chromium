// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_distiller/core/url_utils.h"

#include <optional>
#include <string>

#include "base/android/jni_string.h"
#include "components/web_distiller/core/url_constants.h"
#include "net/base/url_util.h"
#include "third_party/jni_zero/default_conversions.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/web_distiller/core/android/jni_headers/WebDistillerUrlUtils_jni.h"

namespace web_distiller {

namespace url_utils {

namespace android {

static std::optional<std::string>
JNI_WebDistillerUrlUtils_GetDistillerViewUrlFromUrl(const std::string& scheme,
                                                    const std::string& url_str,
                                                    const std::string& title) {
  GURL url(url_str);
  if (!url.is_valid()) {
    return std::nullopt;
  }
  GURL view_url =
      web_distiller::url_utils::GetDistillerViewUrlFromUrl(scheme, url, title);
  if (!view_url.is_valid()) {
    return std::nullopt;
  }
  return view_url.spec();
}

static GURL JNI_WebDistillerUrlUtils_GetOriginalUrlFromDistillerUrl(
    const std::string& viewer_url) {
  GURL url(viewer_url);
  if (!url.is_valid()) {
    return GURL();
  }

  return web_distiller::url_utils::GetOriginalUrlFromDistillerUrl(url);
}

static bool JNI_WebDistillerUrlUtils_IsDistilledPage(const std::string& url) {
  return web_distiller::url_utils::IsDistilledPage(GURL(url));
}

static std::string JNI_WebDistillerUrlUtils_GetValueForKeyInUrl(
    const std::string& url,
    const std::string& key) {
  return web_distiller::url_utils::GetValueForKeyInUrl(GURL(url), key);
}

}  // namespace android

}  // namespace url_utils

}  // namespace web_distiller

DEFINE_JNI(WebDistillerUrlUtils)
