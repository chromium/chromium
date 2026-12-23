// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <string>
#include <vector>

#include "base/android/callback_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "chrome/browser/feed/android/jni_translation.h"
#include "chrome/browser/feed/feed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "components/feed/core/v2/public/feed_api.h"
#include "components/feed/core/v2/public/feed_service.h"
#include "components/variations/variations_ids_provider.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/feed/android/jni_headers/FeedSurfaceScopeDependencyProviderImpl_jni.h"

namespace feed::android {

namespace {

static FeedApi* GetFeedApi(Profile* profile) {
  if (!profile) {
    return nullptr;
  }
  FeedService* service = FeedServiceFactory::GetForBrowserContext(profile);
  if (!service) {
    return nullptr;
  }
  return service->GetStream();
}

jni_zero::ScopedJavaLocalRef<
    JFeedSurfaceScopeDependencyProviderImpl_NetworkResponse>
ToJava(JNIEnv* env, const NetworkResponse& response) {
  return FeedSurfaceScopeDependencyProviderImpl_NetworkResponseJni::New(
      env, response.status_code == 200, response.status_code,
      base::android::ToJavaArrayOfStrings(
          env, response.response_header_names_and_values),
      base::android::ToJavaByteArray(env, response.response_bytes));
}

void OnFetchResourceFinished(
    JNIEnv* env,
    jni_zero::JavaRef<
        JCallback<JFeedSurfaceScopeDependencyProviderImpl_NetworkResponse>>
        callback,
    NetworkResponse response) {
  base::android::RunObjectCallbackAndroid(callback, ToJava(env, response));
}

}  // namespace

static void JNI_FeedSurfaceScopeDependencyProviderImpl_FetchResource(
    JNIEnv* env,
    Profile* profile,
    const GURL& url,
    const std::string& method,
    const std::vector<std::string>& header_name_and_values,
    jni_zero::JavaRef<JArray<int8_t>> j_post_data,
    jni_zero::JavaRef<
        JCallback<JFeedSurfaceScopeDependencyProviderImpl_NetworkResponse>>
        callback_obj) {
  FeedApi* feed_stream_api = GetFeedApi(profile);
  if (!feed_stream_api) {
    OnFetchResourceFinished(env, callback_obj,
                            NetworkResponse(/*response_bytes=*/std::string(),
                                            /*status_code=*/0));
    return;
  }
  std::string post_data;
  base::android::JavaByteArrayToString(env, j_post_data, &post_data);
  feed_stream_api->FetchResource(
      url, method, header_name_and_values, post_data,
      base::BindOnce(
          &OnFetchResourceFinished, env,
          jni_zero::ScopedJavaGlobalRef<JCallback<
              JFeedSurfaceScopeDependencyProviderImpl_NetworkResponse>>(
              callback_obj)));
}

}  // namespace feed::android

DEFINE_JNI(FeedSurfaceScopeDependencyProviderImpl)
