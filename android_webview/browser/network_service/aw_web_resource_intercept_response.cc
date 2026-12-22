// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/network_service/aw_web_resource_intercept_response.h"

#include <memory>
#include <utility>

#include "components/embedder_support/android/util/web_resource_response.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "android_webview/browser_jni_headers/AwWebResourceInterceptResponse_jni.h"

namespace android_webview {

AwWebResourceInterceptResponse::AwWebResourceInterceptResponse(
    jni_zero::JavaRef<JAwWebResourceInterceptResponse> obj)
    : java_object_(obj) {}

AwWebResourceInterceptResponse::~AwWebResourceInterceptResponse() = default;
AwWebResourceInterceptResponse::AwWebResourceInterceptResponse(
    AwWebResourceInterceptResponse&) = default;
AwWebResourceInterceptResponse& AwWebResourceInterceptResponse::operator=(
    AwWebResourceInterceptResponse&) = default;
AwWebResourceInterceptResponse::AwWebResourceInterceptResponse(
    AwWebResourceInterceptResponse&&) = default;
AwWebResourceInterceptResponse& AwWebResourceInterceptResponse::operator=(
    AwWebResourceInterceptResponse&&) = default;

bool AwWebResourceInterceptResponse::RaisedException(JNIEnv* env) const {
  return java_object_->getRaisedException(env);
}

bool AwWebResourceInterceptResponse::HasResponse(JNIEnv* env) const {
  return !!java_object_->getResponse(env);
}

std::unique_ptr<embedder_support::WebResourceResponse>
AwWebResourceInterceptResponse::GetResponse(JNIEnv* env) const {
  return java_object_->getResponse(env);
}

}  // namespace android_webview

DEFINE_JNI(AwWebResourceInterceptResponse)
