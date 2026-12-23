// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PAGE_CONTENT_ANNOTATIONS_ANDROID_PAGE_CONTENT_EXTRACTION_SERVICE_ANDROID_H_
#define CHROME_BROWSER_PAGE_CONTENT_ANNOTATIONS_ANDROID_PAGE_CONTENT_EXTRACTION_SERVICE_ANDROID_H_

#include <cstdint>

#include "base/memory/raw_ptr.h"
#include "base/supports_user_data.h"
#include "chrome/browser/page_content_annotations/service_jni_headers/PageContentExtractionService_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace page_content_annotations {

class PageContentExtractionService;

// JNI bridge for PageContentExtractionService.
class PageContentExtractionServiceAndroid
    : public base::SupportsUserData::Data {
 public:
  // Returns a Java object for the given service.
  static jni_zero::ScopedJavaLocalRef<JPageContentExtractionService>
  GetJavaObject(PageContentExtractionService* service);

  explicit PageContentExtractionServiceAndroid(
      PageContentExtractionService* service);
  ~PageContentExtractionServiceAndroid() override;

  // Called from Java.
  void GetAllCachedTabIds(
      JNIEnv* env,
      jni_zero::JavaRef<JCallback<JArray<int64_t>>> j_callback);

 private:
  raw_ptr<PageContentExtractionService> service_;

  // A reference to the Java counterpart of this class.
  jni_zero::ScopedJavaGlobalRef<JPageContentExtractionService> java_obj_;
};

}  // namespace page_content_annotations

#endif  // CHROME_BROWSER_PAGE_CONTENT_ANNOTATIONS_ANDROID_PAGE_CONTENT_EXTRACTION_SERVICE_ANDROID_H_
