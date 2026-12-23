// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PAGE_IMAGE_SERVICE_ANDROID_IMAGE_SERVICE_BRIDGE_H_
#define CHROME_BROWSER_PAGE_IMAGE_SERVICE_ANDROID_IMAGE_SERVICE_BRIDGE_H_

#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/page_image_service/android/jni_headers/ImageServiceBridge_shared_jni.h"
#include "chrome/browser/profiles/profile.h"
#include "components/page_image_service/image_service.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

// Provides the native implementation of the java bridge. Allowing java code to
// access ImageService.
class ImageServiceBridge {
 public:
  explicit ImageServiceBridge(page_image_service::ImageService* image_service);
  ImageServiceBridge(const ImageServiceBridge&) = delete;
  ImageServiceBridge& operator=(const ImageServiceBridge&) = delete;

  ~ImageServiceBridge();

  // Fetches an image url for the given `page_url`. This request is only made
  // if there's a syncing consent level for the primary account or the
  // underlying datatype is account-bound, `is_account_data`.
  void FetchImageUrlFor(const bool is_account_data,
                        const int32_t client_id,
                        const GURL& page_url,
                        jni_zero::JavaRef<JCallback<JGURL>> j_callback);

 private:
  friend class ImageServiceBridgeTest;
  FRIEND_TEST_ALL_PREFIXES(ImageServiceBridgeTest, TestGetImageUrl);
  FRIEND_TEST_ALL_PREFIXES(ImageServiceBridgeTest,
                           TestGetImageUrlWithInvalidURL);
  FRIEND_TEST_ALL_PREFIXES(ImageServiceBridgeTest, TestHasConsentToFetchImages);

  void FetchImageUrlForImpl(
      const bool is_account_data,
      const page_image_service::mojom::ClientId client_id,
      const GURL& page_url,
      page_image_service::ImageService::ResultCallback callback);

  const raw_ptr<page_image_service::ImageService> image_service_;  // weak
};

#endif  // CHROME_BROWSER_PAGE_IMAGE_SERVICE_ANDROID_IMAGE_SERVICE_BRIDGE_H_
