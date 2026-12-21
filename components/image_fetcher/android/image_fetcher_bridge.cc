// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/image_fetcher/android/image_fetcher_bridge.h"

#include <jni.h>

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

#include "base/android/callback_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "components/embedder_support/android/simple_factory_key/simple_factory_key_handle.h"
#include "components/image_fetcher/android/image_fetcher_service_provider.h"
#include "components/image_fetcher/core/cache/image_cache.h"
#include "components/image_fetcher/core/image_fetcher.h"
#include "components/image_fetcher/core/image_fetcher_metrics_reporter.h"
#include "components/image_fetcher/core/image_fetcher_service.h"
#include "components/keyed_service/core/simple_factory_key.h"
#include "services/data_decoder/public/cpp/data_decoder.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "ui/gfx/android/java_bitmap.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"
#include "url/url_constants.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/image_fetcher/jni_headers/ImageFetcherBridge_jni.h"

using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;
using jni_zero::ScopedJavaLocalRef;

namespace image_fetcher {

BASE_FEATURE(kUpdateImageMetadataOnJavaDiskHit,
             base::FEATURE_DISABLED_BY_DEFAULT);

namespace {

// Keep in sync with postfix found in image_data_store_disk.cc.
const base::FilePath::CharType kPathPostfix[] =
    FILE_PATH_LITERAL("image_data_storage");

// Retained for downstream Java callers that do not yet pass annotations.
// Its eventual removal also requires removing this file from
// tools/traffic_annotation/safe_list.txt.
constexpr net::NetworkTrafficAnnotationTag kTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("cached_image_fetcher", R"(
        semantics {
          sender: "Cached Image Fetcher Fetch"
          description:
            "Fetches and caches images for Chrome features."
          trigger:
            "Triggered when a feature requests an image fetch."
          data: "None."
          destination: WEBSITE
        }
        policy {
          cookies_allowed: NO
          setting:
            "Cache can be cleared through settings."
        policy_exception_justification:
          "This feature allows many different Chrome features to fetch/cache "
          "images and thus there is no Chrome-wide policy to disable it."
      })");

net::NetworkTrafficAnnotationTag GetTrafficAnnotation(int32_t annotation_hash) {
  // Java Params uses -1 for the deprecated overload without an annotation.
  return annotation_hash == -1
             ? kTrafficAnnotation
             : net::NetworkTrafficAnnotationTag::FromJavaAnnotation(
                   annotation_hash);
}

data_decoder::DataDecoder* GetDataDecoder() {
  static base::NoDestructor<data_decoder::DataDecoder> data_decoder;
  return data_decoder.get();
}

// Applies optional network restrictions for untrusted URL callers (e.g. synced
// bookmark metadata).
void ApplyNetworkRestrictions(ImageFetcherParams& params,
                              bool block_local_requests,
                              bool bound_download_size) {
  if (block_local_requests) {
    params.set_block_local_requests(true);
  }
  if (bound_download_size) {
    params.set_max_download_size(
        network::SimpleURLLoader::kMaxBoundedStringDownloadSize);
  }
}

}  // namespace

ImageFetcherBridge::~ImageFetcherBridge() = default;

// static
std::optional<std::string> ImageFetcherBridge::CanonicalizeUrlForCache(
    std::string_view url) {
  GURL gurl(url);
  if (!gurl.is_valid()) {
    return std::nullopt;
  }
  return gurl.spec();
}

// static
ScopedJavaLocalRef<jstring> ImageFetcherBridge::GetFilePath(
    JNIEnv* j_env,
    JavaRef<jobject> j_simple_factory_key,
    JavaRef<jstring> j_url) {
  std::optional<std::string> canonical_url =
      CanonicalizeUrlForCache(base::android::ConvertJavaStringToUTF8(j_url));
  if (!canonical_url) {
    return nullptr;
  }
  SimpleFactoryKey* key =
      simple_factory_key::SimpleFactoryKeyFromJavaHandle(j_simple_factory_key);
  if (!key) {
    return nullptr;
  }

  std::string file_path = image_fetcher::GetImageFetcherCachePath(
      key, base::FilePath(kPathPostfix)
               .Append(ImageCache::HashUrlToKey(*canonical_url))
               .MaybeAsASCII());
  return base::android::ConvertUTF8ToJavaString(j_env, file_path);
}

// static
bool ImageFetcherBridge::ShouldSkipDiskCacheRead(ImageFetcherConfig config) {
  // Java CachedImageFetcher checks the disk cache before calling into native
  // with kDiskCacheOnly/kInMemoryWithDiskCache, so skip the redundant native
  // disk-cache lookup while still populating the cache on network fetch.
  return config == ImageFetcherConfig::kDiskCacheOnly ||
         config == ImageFetcherConfig::kInMemoryWithDiskCache;
}

// static
ImageFetcherParams ImageFetcherBridge::BuildFetchImageDataParams(
    const GURL& url,
    const std::string& client_name,
    int32_t traffic_annotation_hash,
    int32_t expiration_interval_mins,
    bool is_trusted_source,
    bool block_local_requests,
    bool bound_download_size,
    bool skip_disk_cache_read) {
  ImageFetcherParams params(GetTrafficAnnotation(traffic_annotation_hash),
                            client_name);
  if (expiration_interval_mins > 0) {
    params.set_hold_for_expiration_interval(
        base::Minutes(expiration_interval_mins));
  }
  params.set_skip_disk_cache_read(skip_disk_cache_read);
  params.set_data_decoder(GetDataDecoder());
  ApplyNetworkRestrictions(params, block_local_requests, bound_download_size);

  // GIF parsing is not safe in the browser process unless loading from a
  // trusted source.
  if (is_trusted_source && url.SchemeIs(url::kHttpsScheme)) {
    params.set_skip_transcoding(true);
  }
  return params;
}

// static
ImageFetcherParams ImageFetcherBridge::BuildFetchImageParams(
    const std::string& client_name,
    int32_t traffic_annotation_hash,
    int32_t frame_width,
    int32_t frame_height,
    int32_t expiration_interval_mins,
    bool block_local_requests,
    bool bound_download_size,
    bool skip_disk_cache_read) {
  ImageFetcherParams params(GetTrafficAnnotation(traffic_annotation_hash),
                            client_name);
  params.set_frame_size(gfx::Size(frame_width, frame_height));
  if (expiration_interval_mins > 0) {
    params.set_hold_for_expiration_interval(
        base::Minutes(expiration_interval_mins));
  }
  params.set_skip_disk_cache_read(skip_disk_cache_read);
  params.set_data_decoder(GetDataDecoder());
  ApplyNetworkRestrictions(params, block_local_requests, bound_download_size);
  return params;
}

// static
void ImageFetcherBridge::FetchImageData(
    JNIEnv* j_env,
    JavaRef<jobject> j_simple_factory_key,
    const int32_t j_image_fetcher_config,
    JavaRef<jstring> j_url,
    JavaRef<jstring> j_client_name,
    const int32_t j_traffic_annotation_hash,
    const int32_t j_expiration_interval_mins,
    const bool j_is_trusted_source,
    const bool j_block_local_requests,
    const bool j_bound_download_size,
    JavaRef<jobject> j_callback) {
  ScopedJavaGlobalRef<JCallback<JImageDataFetchResult>> callback(j_callback);
  ImageFetcherConfig config =
      static_cast<ImageFetcherConfig>(j_image_fetcher_config);
  std::string url = base::android::ConvertJavaStringToUTF8(j_url);
  std::string client_name =
      base::android::ConvertJavaStringToUTF8(j_client_name);

  GURL gurl(url);
  ImageFetcherParams params = BuildFetchImageDataParams(
      gurl, client_name, j_traffic_annotation_hash, j_expiration_interval_mins,
      j_is_trusted_source, j_block_local_requests, j_bound_download_size,
      ShouldSkipDiskCacheRead(config));
  SimpleFactoryKey* key =
      simple_factory_key::SimpleFactoryKeyFromJavaHandle(j_simple_factory_key);
  if (!key) {
    OnImageDataFetched(callback, base::MakeRefCounted<base::RefCountedString>(),
                       RequestMetadata());
    return;
  }

  image_fetcher::GetImageFetcherService(key)
      ->GetImageFetcher(config)
      ->FetchImageData(
          gurl,
          base::BindOnce(&ImageFetcherBridge::OnImageDataFetched, callback),
          std::move(params));
}

// static
void ImageFetcherBridge::FetchImage(JNIEnv* j_env,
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
                                    JavaRef<jobject> j_callback) {
  ScopedJavaGlobalRef<JCallback<JImageFetchResult>> callback(j_callback);
  ImageFetcherConfig config =
      static_cast<ImageFetcherConfig>(j_image_fetcher_config);
  std::string url = base::android::ConvertJavaStringToUTF8(j_url);
  std::string client_name =
      base::android::ConvertJavaStringToUTF8(j_client_name);

  ImageFetcherParams params = BuildFetchImageParams(
      client_name, j_traffic_annotation_hash, j_frame_width, j_frame_height,
      j_expiration_interval_mins, j_block_local_requests, j_bound_download_size,
      ShouldSkipDiskCacheRead(config));

  SimpleFactoryKey* key =
      simple_factory_key::SimpleFactoryKeyFromJavaHandle(j_simple_factory_key);
  if (!key) {
    OnImageFetched(callback, gfx::Image(), RequestMetadata());
    return;
  }

  image_fetcher::GetImageFetcherService(key)
      ->GetImageFetcher(config)
      ->FetchImage(
          GURL(url),
          base::BindOnce(&ImageFetcherBridge::OnImageFetched, callback),
          std::move(params));
}

// static
void ImageFetcherBridge::ReportEvent(JNIEnv* j_env,
                                     JavaRef<jstring> j_client_name,
                                     const int32_t j_event_id) {
  std::string client_name =
      base::android::ConvertJavaStringToUTF8(j_client_name);
  ImageFetcherEvent event = static_cast<ImageFetcherEvent>(j_event_id);
  ImageFetcherMetricsReporter::ReportEvent(client_name, event);
}

// static
void ImageFetcherBridge::ReportCacheHitTime(JNIEnv* j_env,
                                            JavaRef<jstring> j_client_name,
                                            const int64_t start_time_millis) {
  std::string client_name =
      base::android::ConvertJavaStringToUTF8(j_client_name);
  base::Time start_time =
      base::Time::FromMillisecondsSinceUnixEpoch(start_time_millis);
  ImageFetcherMetricsReporter::ReportImageLoadFromCacheTimeJava(client_name,
                                                                start_time);
}

// static
void ImageFetcherBridge::ReportTotalFetchTimeFromNative(
    JNIEnv* j_env,
    JavaRef<jstring> j_client_name,
    const int64_t start_time_millis) {
  std::string client_name =
      base::android::ConvertJavaStringToUTF8(j_client_name);
  base::Time start_time =
      base::Time::FromMillisecondsSinceUnixEpoch(start_time_millis);
  ImageFetcherMetricsReporter::ReportTotalFetchFromNativeTimeJava(client_name,
                                                                  start_time);
}

// static
void ImageFetcherBridge::UpdateImageMetadata(
    JNIEnv* j_env,
    JavaRef<jobject> j_simple_factory_key,
    JavaRef<jstring> j_url) {
  SimpleFactoryKey* key =
      simple_factory_key::SimpleFactoryKeyFromJavaHandle(j_simple_factory_key);
  if (!key || key->IsOffTheRecord()) {
    return;
  }

  if (!base::FeatureList::IsEnabled(kUpdateImageMetadataOnJavaDiskHit)) {
    return;
  }

  std::optional<std::string> canonical_url =
      CanonicalizeUrlForCache(base::android::ConvertJavaStringToUTF8(j_url));
  if (!canonical_url) {
    return;
  }

  if (auto* service = image_fetcher::GetImageFetcherService(key)) {
    service->UpdateImageMetadata(*canonical_url);
  }
}

// ------------------ JNI functions ------------------
// static
static ScopedJavaLocalRef<jstring> JNI_ImageFetcherBridge_GetFilePath(
    JNIEnv* j_env,
    JavaRef<jobject> j_simple_factory_key,
    JavaRef<jstring> j_url) {
  return ImageFetcherBridge::GetFilePath(j_env, j_simple_factory_key, j_url);
}

// static
static void JNI_ImageFetcherBridge_FetchImageData(
    JNIEnv* j_env,
    JavaRef<jobject> j_simple_factory_key,
    const int32_t j_image_fetcher_config,
    JavaRef<jstring> j_url,
    JavaRef<jstring> j_client_name,
    const int32_t j_traffic_annotation_hash,
    const int32_t j_expiration_interval_mins,
    const jboolean j_is_trusted_source,
    const bool j_block_local_requests,
    const bool j_bound_download_size,
    JavaRef<jobject> j_callback) {
  ImageFetcherBridge::FetchImageData(
      j_env, j_simple_factory_key, j_image_fetcher_config, j_url, j_client_name,
      j_traffic_annotation_hash, j_expiration_interval_mins,
      j_is_trusted_source, j_block_local_requests, j_bound_download_size,
      j_callback);
}

// static
static void JNI_ImageFetcherBridge_FetchImage(
    JNIEnv* j_env,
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
    JavaRef<jobject> j_callback) {
  ImageFetcherBridge::FetchImage(
      j_env, j_simple_factory_key, j_image_fetcher_config, j_url, j_client_name,
      j_traffic_annotation_hash, j_frame_width, j_frame_height,
      j_expiration_interval_mins, j_block_local_requests, j_bound_download_size,
      j_callback);
}

// static
static void JNI_ImageFetcherBridge_ReportEvent(JNIEnv* j_env,
                                               JavaRef<jstring> j_client_name,
                                               const int32_t j_event_id) {
  ImageFetcherBridge::ReportEvent(j_env, j_client_name, j_event_id);
}

// static
static void JNI_ImageFetcherBridge_ReportCacheHitTime(
    JNIEnv* j_env,
    JavaRef<jstring> j_client_name,
    const int64_t start_time_millis) {
  ImageFetcherBridge::ReportCacheHitTime(j_env, j_client_name,
                                         start_time_millis);
}

// static
static void JNI_ImageFetcherBridge_ReportTotalFetchTimeFromNative(
    JNIEnv* j_env,
    JavaRef<jstring> j_client_name,
    const int64_t start_time_millis) {
  ImageFetcherBridge::ReportTotalFetchTimeFromNative(j_env, j_client_name,
                                                     start_time_millis);
}

// static
static void JNI_ImageFetcherBridge_UpdateImageMetadata(
    JNIEnv* j_env,
    JavaRef<jobject> j_simple_factory_key,
    JavaRef<jstring> j_url) {
  ImageFetcherBridge::UpdateImageMetadata(j_env, j_simple_factory_key, j_url);
}

// ------------------ Private functions ------------------

// static
ScopedJavaLocalRef<jobject> ImageFetcherBridge::ConvertRequestMetadataToJava(
    JNIEnv* j_env,
    const RequestMetadata& request_metadata) {
  ScopedJavaLocalRef<jstring> j_mime_type =
      base::android::ConvertUTF8ToJavaString(j_env, request_metadata.mime_type);
  ScopedJavaLocalRef<jstring> j_content_location_header =
      base::android::ConvertUTF8ToJavaString(
          j_env, request_metadata.content_location_header);
  return Java_ImageFetcherBridge_createRequestMetadata(
      j_env, j_mime_type,
      static_cast<int32_t>(request_metadata.http_response_code),
      static_cast<int32_t>(request_metadata.net_error),
      j_content_location_header);
}

// static
ScopedJavaLocalRef<jobject> ImageFetcherBridge::CreateJavaImageDataFetchResult(
    JNIEnv* j_env,
    JavaRef<jbyteArray> j_image_data,
    JavaRef<jobject> j_request_metadata) {
  // Wrap raw JNI types with JavaRef for the jni_zero helper.
  return Java_ImageFetcherBridge_createImageDataFetchResult(j_env, j_image_data,
                                                            j_request_metadata);
}

// static
ScopedJavaLocalRef<jobject> ImageFetcherBridge::CreateJavaImageFetchResult(
    JNIEnv* j_env,
    JavaRef<jobject> j_bitmap,
    JavaRef<jobject> j_request_metadata) {
  // Wrap raw JNI types with JavaRef for the jni_zero helper.
  return Java_ImageFetcherBridge_createImageFetchResult(j_env, j_bitmap,
                                                        j_request_metadata);
}

// static
void ImageFetcherBridge::OnImageDataFetched(
    ScopedJavaGlobalRef<JCallback<JImageDataFetchResult>> callback,
    ImageData image_data,
    const RequestMetadata& request_metadata) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ScopedJavaLocalRef<jbyteArray> j_bytes =
      base::android::ToJavaByteArray(env, base::span(*image_data));

  ScopedJavaLocalRef<jobject> j_request_metadata =
      ConvertRequestMetadataToJava(env, request_metadata);

  ScopedJavaLocalRef<JImageDataFetchResult> j_image_data_result =
      CreateJavaImageDataFetchResult(env, j_bytes, j_request_metadata);

  base::android::RunObjectCallbackAndroid(callback, j_image_data_result);
}

// static
void ImageFetcherBridge::OnImageFetched(
    ScopedJavaGlobalRef<JCallback<JImageFetchResult>> callback,
    const gfx::Image& image,
    const RequestMetadata& request_metadata) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_bitmap;
  if (!image.IsEmpty()) {
    j_bitmap = gfx::ConvertToJavaBitmap(*image.ToSkBitmap());
  }
  ScopedJavaLocalRef<jobject> j_request_metadata =
      ConvertRequestMetadataToJava(env, request_metadata);
  ScopedJavaLocalRef<JImageFetchResult> j_image_fetch_result =
      CreateJavaImageFetchResult(env, j_bitmap, j_request_metadata);

  base::android::RunObjectCallbackAndroid(callback, j_image_fetch_result);
}

}  // namespace image_fetcher

DEFINE_JNI(ImageFetcherBridge)
