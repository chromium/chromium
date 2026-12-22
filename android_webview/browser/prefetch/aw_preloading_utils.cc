// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/prefetch/aw_preloading_utils.h"

#include "android_webview/common/aw_features.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/strings/string_util.h"
#include "content/public/common/content_features.h"
#include "net/http/http_no_vary_search_data.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "android_webview/browser_jni_headers/AwNoVarySearchData_jni.h"
#include "android_webview/browser_jni_headers/AwPrefetchParameters_jni.h"

namespace android_webview {

net::HttpRequestHeaders GetAdditionalHeadersFromPrefetchParameters(
    JNIEnv* env,
    jni_zero::JavaRef<JAwPrefetchParameters> prefetch_params) {
  // TODO(crbug.com/372915075): Implement tests for adding additional headers.
  net::HttpRequestHeaders additional_headers = {};
  if (prefetch_params) {
    std::map<std::string, std::string> additional_headers_map =
        prefetch_params->getAdditionalHeaders(env);

    for (const auto& header : additional_headers_map) {
      additional_headers.SetHeader(header.first, header.second);
    }
  }
  return additional_headers;
}

std::optional<net::HttpNoVarySearchData>
GetExpectedNoVarySearchFromPrefetchParameters(
    JNIEnv* env,
    jni_zero::JavaRef<JAwPrefetchParameters> prefetch_params) {
  // TODO(crbug.com/372915075): Implement tests for constructing expected no
  // vary search.
  std::optional<net::HttpNoVarySearchData> expected_no_vary_search;
  if (prefetch_params) {
    jni_zero::ScopedJavaLocalRef<JAwNoVarySearchData> no_vary_search_jobj =
        prefetch_params->getExpectedNoVarySearch(env);

    if (no_vary_search_jobj) {
      const bool vary_on_key_order =
          no_vary_search_jobj->getVaryOnKeyOrder(env);
      const bool ignore_differences_in_params =
          no_vary_search_jobj->getIgnoreDifferencesInParameters(env);

      if (ignore_differences_in_params) {
        expected_no_vary_search =
            net::HttpNoVarySearchData::CreateFromVaryParams(
                no_vary_search_jobj->getConsideredQueryParameters(env),
                vary_on_key_order);
      } else {
        expected_no_vary_search =
            net::HttpNoVarySearchData::CreateFromNoVaryParams(
                no_vary_search_jobj->getIgnoredQueryParameters(env),
                vary_on_key_order);
      }
    }
  }
  return expected_no_vary_search;
}

bool GetIsJavaScriptEnabledFromPrefetchParameters(
    JNIEnv* env,
    jni_zero::JavaRef<JAwPrefetchParameters> prefetch_params) {
  if (!prefetch_params) {
    return false;
  }
  return prefetch_params->getIsJavascriptEnabled(env);
}

std::optional<int> GetVariationsIdFromPrefetchParameters(
    JNIEnv* env,
    jni_zero::JavaRef<JAwPrefetchParameters> prefetch_params) {
  if (!prefetch_params) {
    return std::nullopt;
  }

  jni_zero::ScopedJavaLocalRef<JInteger> j_integer =
      prefetch_params->getVariationsId(env);
  if (!j_integer) {
    return std::nullopt;
  }

  return jni_zero::FromJniType<int32_t>(j_integer);
}

// TODO(crbug.com/455296998): Remove this code for M145.
bool GetShouldBypassHttpCacheFromHeaders(net::HttpRequestHeaders& headers,
                                         bool remove_header) {
  std::optional<std::string> header_value =
      headers.GetHeader(kDisableHttpCacheHeader);
  if (header_value) {
    bool should_bypass = (header_value.value() == "1");
    if (remove_header) {
      headers.RemoveHeader(kDisableHttpCacheHeader);
    }
    return should_bypass;
  }
  return false;
}

bool IsWebViewPrefetchOffTheMainThreadEnabled() {
  return base::FeatureList::IsEnabled(
             features::kWebViewPrefetchOffTheMainThread) &&
         base::FeatureList::IsEnabled(::features::kPrefetchOffTheMainThread);
}

}  // namespace android_webview

DEFINE_JNI(AwNoVarySearchData)
DEFINE_JNI(AwPrefetchParameters)
