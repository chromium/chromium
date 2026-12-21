// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_IMAGE_FETCHER_ANDROID_IMAGE_FETCHER_BRIDGE_H_
#define COMPONENTS_IMAGE_FETCHER_ANDROID_IMAGE_FETCHER_BRIDGE_H_

#include <jni.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "components/image_fetcher/core/image_fetcher.h"
#include "components/image_fetcher/core/image_fetcher_service.h"
#include "components/image_fetcher/core/image_fetcher_types.h"
#include "components/image_fetcher/core/request_metadata.h"
#include "components/image_fetcher/jni_headers/ImageFetcherBridge_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"

using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;
using jni_zero::ScopedJavaLocalRef;
namespace image_fetcher {

// Gates updating native ImageCache `last_used_time` metadata after Java disk
// cache hits in `ImageFetcherBridge::UpdateImageMetadata()`.
BASE_DECLARE_FEATURE(kUpdateImageMetadataOnJavaDiskHit);

// Native counterpart of ImageFetcherBridge.java.
class ImageFetcherBridge {
 public:
  // Not copyable or movable
  ImageFetcherBridge(const ImageFetcherBridge&) = delete;
  ImageFetcherBridge& operator=(const ImageFetcherBridge&) = delete;
  ImageFetcherBridge(ImageFetcherBridge&&) = delete;
  ImageFetcherBridge& operator=(ImageFetcherBridge&&) = delete;

  static ScopedJavaLocalRef<jstring> GetFilePath(
      JNIEnv* j_env,
      JavaRef<jobject> j_simple_factory_key,
      JavaRef<jstring> j_url);

  static void FetchImageData(JNIEnv* j_env,
                             JavaRef<jobject> j_simple_factory_key,
                             const int32_t j_image_fetcher_config,
                             JavaRef<jstring> j_url,
                             JavaRef<jstring> j_client_name,
                             const int32_t j_traffic_annotation_hash,
                             const int32_t j_expiration_interval_mins,
                             const bool j_is_trusted_source,
                             const bool j_block_local_requests,
                             const bool j_bound_download_size,
                             JavaRef<jobject> j_callback);

  static void FetchImage(JNIEnv* j_env,
                         JavaRef<jobject> j_simple_factory_key,
                         const int32_t j_image_fetcher_config,
                         JavaRef<jstring> j_url,
                         JavaRef<jstring> j_client_name,
                         const int32_t j_traffic_annotation_hash,
                         const int32_t j_frame_width,
                         const int32_t j_frame_height,
                         const int32_t j_expiration_interval_mins,
                         const bool j_block_local_requests,
                         const bool j_bound_download_size,
                         JavaRef<jobject> j_callback);

  static void ReportEvent(JNIEnv* j_env,
                          JavaRef<jstring> j_client_name,
                          const int32_t j_event_id);

  static void ReportCacheHitTime(JNIEnv* j_env,
                                 JavaRef<jstring> j_client_name,
                                 const int64_t start_time_millis);

  static void ReportTotalFetchTimeFromNative(JNIEnv* j_env,
                                             JavaRef<jstring> j_client_name,
                                             const int64_t start_time_millis);

  static void UpdateImageMetadata(JNIEnv* j_env,
                                  JavaRef<jobject> j_simple_factory_key,
                                  JavaRef<jstring> j_url);

  static std::optional<std::string> CanonicalizeUrlForCache(
      std::string_view url);

  static bool ShouldSkipDiskCacheRead(ImageFetcherConfig config);

  static ImageFetcherParams BuildFetchImageDataParams(
      const GURL& url,
      const std::string& client_name,
      int32_t traffic_annotation_hash,
      int32_t expiration_interval_mins,
      bool is_trusted_source,
      bool block_local_requests,
      bool bound_download_size,
      bool skip_disk_cache_read = false);

  static ImageFetcherParams BuildFetchImageParams(
      const std::string& client_name,
      int32_t traffic_annotation_hash,
      int32_t frame_width,
      int32_t frame_height,
      int32_t expiration_interval_mins,
      bool block_local_requests,
      bool bound_download_size,
      bool skip_disk_cache_read = false);

 private:
  ImageFetcherBridge();
  ~ImageFetcherBridge();

  static ScopedJavaLocalRef<jobject> ConvertRequestMetadataToJava(
      JNIEnv* j_env,
      const RequestMetadata& request_metadata);

  static ScopedJavaLocalRef<jobject> CreateJavaImageDataFetchResult(
      JNIEnv* j_env,
      JavaRef<jbyteArray> j_image_data,
      JavaRef<jobject> j_request_metadata);

  static ScopedJavaLocalRef<jobject> CreateJavaImageFetchResult(
      JNIEnv* j_env,
      JavaRef<jobject> j_bitmap,
      JavaRef<jobject> j_request_metadata);

  static void OnImageDataFetched(
      ScopedJavaGlobalRef<JCallback<JImageDataFetchResult>> callback,
      ImageData image_data,
      const RequestMetadata& request_metadata);

  static void OnImageFetched(
      ScopedJavaGlobalRef<JCallback<JImageFetchResult>> callback,
      const gfx::Image& image,
      const RequestMetadata& request_metadata);
};

}  // namespace image_fetcher

#endif  // COMPONENTS_IMAGE_FETCHER_ANDROID_IMAGE_FETCHER_BRIDGE_H_
