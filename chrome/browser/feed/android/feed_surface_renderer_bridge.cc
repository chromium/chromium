// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/feed/android/feed_surface_renderer_bridge.h"

#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

#include "base/android/callback_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/time/time.h"
#include "chrome/browser/feed/android/feed_reliability_logging_bridge.h"
#include "chrome/browser/feed/android/jni_translation.h"
#include "chrome/browser/feed/feed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "components/feed/core/proto/v2/ui.pb.h"
#include "components/feed/core/v2/public/feed_api.h"
#include "components/feed/core/v2/public/feed_service.h"
#include "components/feed/core/v2/public/stream_type.h"
#include "components/feed/core/v2/public/types.h"
#include "components/variations/variations_ids_provider.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/feed/android/jni_headers/FeedSurfaceRendererBridge_jni.h"

using base::android::ToJavaByteArray;
using jni_zero::JavaRef;

namespace feed::android {
namespace {

FeedApi* GetFeedApi(Profile* profile) {
  FeedService* service = FeedServiceFactory::GetForBrowserContext(profile);
  return service ? service->GetStream() : nullptr;
}

SurfaceId FromJavaSurfaceId(int32_t surface_id) {
  return feed::SurfaceId::FromUnsafeValue(surface_id);
}

}  // namespace

static jni_zero::JniUniquePtr<FeedSurfaceRendererBridge>
JNI_FeedSurfaceRendererBridge_Init(
    JavaRef<JFeedSurfaceRendererBridge> j_this,
    Profile* profile,
    int32_t stream_kind,
    FeedReliabilityLoggingBridge* reliability_logging_bridge) {
  return jni_zero::MakeUnique<FeedSurfaceRendererBridge>(
      j_this, profile, stream_kind, reliability_logging_bridge);
}

FeedSurfaceRendererBridge::FeedSurfaceRendererBridge(
    JavaRef<JFeedSurfaceRendererBridge> j_this,
    Profile* profile,
    int32_t stream_kind,
    FeedReliabilityLoggingBridge* reliability_logging_bridge)
    : feed_stream_api_(nullptr),
      reliability_logging_bridge_(reliability_logging_bridge) {
  java_ref_.Reset(j_this);

  feed_stream_api_ = GetFeedApi(profile);
  if (!feed_stream_api_) {
    return;
  }

  surface_id_ = feed_stream_api_->CreateSurface(
      StreamType(static_cast<StreamKind>(stream_kind)));
}

FeedSurfaceRendererBridge::~FeedSurfaceRendererBridge() {
  if (feed_stream_api_) {
    if (attached_) {
      feed_stream_api_->DetachSurface(surface_id_);
    }
    feed_stream_api_->DestroySurface(surface_id_);
  }
}

ReliabilityLoggingBridge&
FeedSurfaceRendererBridge::GetReliabilityLoggingBridge() {
  return *reliability_logging_bridge_;
}

void FeedSurfaceRendererBridge::StreamUpdate(
    const feedui::StreamUpdate& stream_update) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  int32_t data_size = stream_update.ByteSizeLong();

  std::vector<uint8_t> data(data_size);
  stream_update.SerializeToArray(data.data(), data_size);
  java_ref_->onStreamUpdated(env, ToJavaByteArray(env, data));
}

void FeedSurfaceRendererBridge::ReplaceDataStoreEntry(std::string_view key,
                                                      std::string_view data) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_ref_->replaceDataStoreEntry(
      env, base::android::ConvertUTF8ToJavaString(env, key),
      base::android::ToJavaByteArray(env, base::as_byte_span(data)));
}

void FeedSurfaceRendererBridge::RemoveDataStoreEntry(std::string_view key) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_ref_->removeDataStoreEntry(
      env, base::android::ConvertUTF8ToJavaString(env, key));
}

void FeedSurfaceRendererBridge::LoadMore(
    base::OnceCallback<void(bool)> callback) {
  if (!feed_stream_api_) {
    return;
  }
  feed_stream_api_->LoadMore(surface_id_, std::move(callback));
}

void FeedSurfaceRendererBridge::ManualRefresh(
    base::OnceCallback<void(bool)> callback) {
  if (!feed_stream_api_) {
    return;
  }
  feed_stream_api_->ManualRefresh(surface_id_, std::move(callback));
}

static void JNI_FeedSurfaceRendererBridge_ProcessThereAndBackAgain(
    JNIEnv* env,
    Profile* profile,
    JavaRef<JArray<int8_t>> data,
    JavaRef<JArray<int8_t>> logging_parameters) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  std::string data_string;
  base::android::JavaByteArrayToString(env, data, &data_string);
  feed_api->ProcessThereAndBackAgain(
      data_string, ToNativeLoggingParameters(env, logging_parameters));
}

static int JNI_FeedSurfaceRendererBridge_ExecuteEphemeralChange(
    JNIEnv* env,
    Profile* profile,
    int32_t surface_id,
    JavaRef<JArray<int8_t>> data) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return 0;
  }
  std::string data_string;
  base::android::JavaByteArrayToString(env, data, &data_string);
  return feed_api
      ->CreateEphemeralChangeFromPackedData(FromJavaSurfaceId(surface_id),
                                            data_string)
      .GetUnsafeValue();
}

static void JNI_FeedSurfaceRendererBridge_CommitEphemeralChange(
    Profile* profile,
    int32_t surface_id,
    int change_id) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  feed_api->CommitEphemeralChange(FromJavaSurfaceId(surface_id),
                                  EphemeralChangeId(change_id));
}

static void JNI_FeedSurfaceRendererBridge_DiscardEphemeralChange(
    Profile* profile,
    int32_t surface_id,
    int change_id) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  feed_api->RejectEphemeralChange(FromJavaSurfaceId(surface_id),
                                  EphemeralChangeId(change_id));
}

void FeedSurfaceRendererBridge::SurfaceOpened() {
  if (feed_stream_api_ && !attached_) {
    attached_ = true;
    feed_stream_api_->AttachSurface(surface_id_, this);
  }
}

void FeedSurfaceRendererBridge::SurfaceClosed() {
  if (feed_stream_api_ && attached_) {
    attached_ = false;
    feed_stream_api_->DetachSurface(surface_id_);
  }
}

static void JNI_FeedSurfaceRendererBridge_ReportOpenAction(
    Profile* profile,
    int32_t surface_id,
    const GURL& url,
    const std::string& slice_id,
    int action_type) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  feed_api->ReportOpenAction(url, FromJavaSurfaceId(surface_id), slice_id,
                             static_cast<OpenActionType>(action_type));
}

static void JNI_FeedSurfaceRendererBridge_ReportOpenVisitComplete(
    Profile* profile,
    int32_t surface_id,
    int64_t visitTimeMs) {
  FeedApi* api = GetFeedApi(profile);
  if (!api) {
    return;
  }
  api->ReportOpenVisitComplete(FromJavaSurfaceId(surface_id),
                               base::Milliseconds(visitTimeMs));
}

static void JNI_FeedSurfaceRendererBridge_ReportSliceViewed(
    Profile* profile,
    int32_t surface_id,
    const std::string& slice_id) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  feed_api->ReportSliceViewed(FromJavaSurfaceId(surface_id), slice_id);
}

static void JNI_FeedSurfaceRendererBridge_ReportFeedViewed(Profile* profile,
                                                           int32_t surface_id) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  feed_api->ReportFeedViewed(FromJavaSurfaceId(surface_id));
}

static void JNI_FeedSurfaceRendererBridge_ReportStreamScrolled(
    Profile* profile,
    int32_t surface_id,
    int distance_dp) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  feed_api->ReportStreamScrolled(FromJavaSurfaceId(surface_id), distance_dp);
}

static void JNI_FeedSurfaceRendererBridge_ReportStreamScrollStart(
    Profile* profile,
    int32_t surface_id) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  feed_api->ReportStreamScrollStart(FromJavaSurfaceId(surface_id));
}

static void JNI_FeedSurfaceRendererBridge_ReportOtherUserAction(
    Profile* profile,
    int32_t surface_id,
    int action_type) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  feed_api->ReportOtherUserAction(FromJavaSurfaceId(surface_id),
                                  static_cast<FeedUserActionType>(action_type));
}

int FeedSurfaceRendererBridge::GetSurfaceId() {
  return surface_id_.GetUnsafeValue();
}

static int64_t JNI_FeedSurfaceRendererBridge_GetLastFetchTimeMs(
    Profile* profile,
    int32_t surface_id) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return 0;
  }
  return feed_api->GetLastFetchTime(FromJavaSurfaceId(surface_id))
      .InMillisecondsFSinceUnixEpoch();
}

static std::vector<std::string> JNI_FeedSurfaceRendererBridge_GetFeedUrls(
    Profile* profile,
    int32_t surface_id) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return {};
  }
  return feed_api->GetFeedUrls(FromJavaSurfaceId(surface_id));
}

static void JNI_FeedSurfaceRendererBridge_ReportInfoCardTrackViewStarted(
    Profile* profile,
    int32_t surface_id,
    int info_card_type) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  feed_api->ReportInfoCardTrackViewStarted(FromJavaSurfaceId(surface_id),
                                           info_card_type);
}

static void JNI_FeedSurfaceRendererBridge_ReportInfoCardViewed(
    Profile* profile,
    int32_t surface_id,
    int info_card_type,
    int minimum_view_interval_seconds) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  feed_api->ReportInfoCardViewed(FromJavaSurfaceId(surface_id), info_card_type,
                                 minimum_view_interval_seconds);
}

static void JNI_FeedSurfaceRendererBridge_ReportInfoCardClicked(
    Profile* profile,
    int32_t surface_id,
    int info_card_type) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  feed_api->ReportInfoCardClicked(FromJavaSurfaceId(surface_id),
                                  info_card_type);
}

static void JNI_FeedSurfaceRendererBridge_ReportInfoCardDismissedExplicitly(
    Profile* profile,
    int32_t surface_id,
    int info_card_type) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  feed_api->ReportInfoCardDismissedExplicitly(FromJavaSurfaceId(surface_id),
                                              info_card_type);
}

static void JNI_FeedSurfaceRendererBridge_ResetInfoCardStates(
    Profile* profile,
    int32_t surface_id,
    int info_card_type) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  feed_api->ResetInfoCardStates(FromJavaSurfaceId(surface_id), info_card_type);
}

static void JNI_FeedSurfaceRendererBridge_InvalidateContentCacheFor(
    Profile* profile,
    int32_t stream_kind) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  feed_api->InvalidateContentCacheFor((static_cast<StreamKind>(stream_kind)));
}

static void JNI_FeedSurfaceRendererBridge_ContentViewed(Profile* profile,
                                                        int32_t surface_id,
                                                        int64_t docid) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  feed_api->RecordContentViewed(FromJavaSurfaceId(surface_id), docid);
}

static void
JNI_FeedSurfaceRendererBridge_ReportContentSliceVisibleTimeForGoodVisits(
    Profile* profile,
    int32_t surface_id,
    int64_t elapsed_ms) {
  FeedApi* feed_api = GetFeedApi(profile);
  if (!feed_api) {
    return;
  }
  feed_api->ReportContentSliceVisibleTimeForGoodVisits(
      FromJavaSurfaceId(surface_id), base::Milliseconds(elapsed_ms));
}

}  // namespace feed::android

DEFINE_JNI(FeedSurfaceRendererBridge)
