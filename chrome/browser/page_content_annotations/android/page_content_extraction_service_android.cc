// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/page_content_annotations/android/page_content_extraction_service_android.h"

#include "base/android/callback_android.h"
#include "base/android/jni_array.h"
#include "base/functional/bind.h"
#include "chrome/browser/page_content_annotations/service_jni_headers/PageContentExtractionService_jni.h"
#include "components/page_content_annotations/content/page_content_extraction_service.h"

using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace page_content_annotations {
namespace {

const char kPageContentExtractionServiceBridgeKey[] =
    "page_content_extraction_service_bridge";

}  // namespace

// static
ScopedJavaLocalRef<JPageContentExtractionService>
PageContentExtractionServiceAndroid::GetJavaObject(
    PageContentExtractionService* service) {
  if (!service->GetUserData(kPageContentExtractionServiceBridgeKey)) {
    service->SetUserData(
        kPageContentExtractionServiceBridgeKey,
        std::make_unique<PageContentExtractionServiceAndroid>(service));
  }

  PageContentExtractionServiceAndroid* bridge =
      static_cast<PageContentExtractionServiceAndroid*>(
          service->GetUserData(kPageContentExtractionServiceBridgeKey));

  return ScopedJavaLocalRef<JPageContentExtractionService>(bridge->java_obj_);
}

PageContentExtractionServiceAndroid::PageContentExtractionServiceAndroid(
    PageContentExtractionService* service)
    : service_(service) {
  CHECK(service_, base::NotFatalUntil::M161);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_obj_.Reset(env, PageContentExtractionServiceJni::create(
                           env, reinterpret_cast<int64_t>(this)));
}

PageContentExtractionServiceAndroid::~PageContentExtractionServiceAndroid() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_obj_->clearNativePtr(env);
}

void PageContentExtractionServiceAndroid::GetAllCachedTabIds(
    JNIEnv* env,
    JavaRef<JCallback<JArray<int64_t>>> j_callback) {
  if (!service_ || !service_->IsOnDiskCacheEnabled()) {
    base::android::RunObjectCallbackAndroid(
        j_callback,
        base::android::ToJavaLongArray(env, std::vector<int64_t>()));
    return;
  }
  service_->GetOnDiskCachedTabIds(base::BindOnce(
      [](JavaRef<JCallback<JArray<int64_t>>> callback,
         std::vector<int64_t> tab_ids) {
        JNIEnv* env = jni_zero::AttachCurrentThread();
        base::android::RunObjectCallbackAndroid(
            callback, base::android::ToJavaLongArray(env, tab_ids));
      },
      jni_zero::ScopedJavaGlobalRef<JCallback<JArray<int64_t>>>(j_callback)));
}

}  // namespace page_content_annotations

DEFINE_JNI(PageContentExtractionService)
