// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/webapps/webapp_registry.h"

#include "base/android/jni_string.h"
#include "base/logging.h"
#include "chrome/browser/android/browsing_data/url_filter_bridge.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/WebappRegistry_jni.h"

void WebappRegistry::UnregisterWebappsForUrls(
    const base::RepeatingCallback<bool(const GURL&)>& url_filter) {
  // |filter_bridge| is destroyed from its Java counterpart.
  UrlFilterBridge* filter_bridge = new UrlFilterBridge(url_filter);

  WebappRegistryJni::unregisterWebappsForUrls(jni_zero::AttachCurrentThread(),
                                              filter_bridge->j_bridge());
}

void WebappRegistry::ClearWebappHistoryForUrls(
    const base::RepeatingCallback<bool(const GURL&)>& url_filter) {
  // |filter_bridge| is destroyed from its Java counterpart.
  UrlFilterBridge* filter_bridge = new UrlFilterBridge(url_filter);

  WebappRegistryJni::clearWebappHistoryForUrls(jni_zero::AttachCurrentThread(),
                                               filter_bridge->j_bridge());
}

std::vector<std::string> WebappRegistry::GetOriginsWithWebApk() {
  return WebappRegistryJni::getOriginsWithWebApkAsArray(
      jni_zero::AttachCurrentThread());
}

std::vector<std::string> WebappRegistry::GetOriginsWithInstalledApp() {
  return WebappRegistryJni::getOriginsWithInstalledAppAsArray(
      jni_zero::AttachCurrentThread());
}

DEFINE_JNI(WebappRegistry)
