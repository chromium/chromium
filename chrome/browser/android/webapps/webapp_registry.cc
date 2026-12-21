// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/webapps/webapp_registry.h"

#include "base/android/jni_array.h"
#include "base/logging.h"
#include "chrome/browser/android/browsing_data/url_filter_bridge.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/WebappRegistry_jni.h"

using jni_zero::ScopedJavaLocalRef;

void WebappRegistry::UnregisterWebappsForUrls(
    const base::RepeatingCallback<bool(const GURL&)>& url_filter) {
  // |filter_bridge| is destroyed from its Java counterpart.
  UrlFilterBridge* filter_bridge = new UrlFilterBridge(url_filter);

  Java_WebappRegistry_unregisterWebappsForUrls(jni_zero::AttachCurrentThread(),
                                               filter_bridge->j_bridge());
}

void WebappRegistry::ClearWebappHistoryForUrls(
    const base::RepeatingCallback<bool(const GURL&)>& url_filter) {
  // |filter_bridge| is destroyed from its Java counterpart.
  UrlFilterBridge* filter_bridge = new UrlFilterBridge(url_filter);

  Java_WebappRegistry_clearWebappHistoryForUrls(jni_zero::AttachCurrentThread(),
                                                filter_bridge->j_bridge());
}

std::vector<std::string> WebappRegistry::GetOriginsWithWebApk() {
  JNIEnv* env = jni_zero::AttachCurrentThread();

  ScopedJavaLocalRef<JArray<jstring>> java_result =
      WebappRegistryJni::getOriginsWithWebApkAsArray(env);

  std::vector<std::string> origins;
  base::android::AppendJavaStringArrayToStringVector(env, java_result,
                                                     &origins);
  return origins;
}

std::vector<std::string> WebappRegistry::GetOriginsWithInstalledApp() {
  JNIEnv* env = jni_zero::AttachCurrentThread();

  ScopedJavaLocalRef<JArray<jstring>> java_result =
      WebappRegistryJni::getOriginsWithInstalledAppAsArray(env);

  std::vector<std::string> origins;
  base::android::AppendJavaStringArrayToStringVector(env, java_result,
                                                     &origins);
  return origins;
}

DEFINE_JNI(WebappRegistry)
