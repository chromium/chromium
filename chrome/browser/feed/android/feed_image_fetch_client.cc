// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "chrome/browser/feed/feed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "components/feed/core/v2/public/feed_api.h"
#include "components/feed/core/v2/public/feed_service.h"
#include "components/feed/core/v2/public/types.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/feed/android/jni_headers/FeedImageFetchClient_jni.h"

using jni_zero::JavaRef;

namespace feed {
namespace {

void OnFetchFinished(jni_zero::ScopedJavaGlobalRef<
                         JImageFetchClient_HttpResponseConsumer> callback,
                     NetworkResponse response) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  FeedImageFetchClientJni::onHttpResponse(
      env, callback, response.status_code,
      base::android::ToJavaByteArray(env, response.response_bytes));
}

FeedApi* GetFeedStream() {
  Profile* profile = ProfileManager::GetLastUsedProfile();
  if (!profile)
    return nullptr;

  FeedService* feed_service = FeedServiceFactory::GetForBrowserContext(profile);
  if (!feed_service)
    return nullptr;

  return feed_service->GetStream();
}

}  // namespace

static int32_t JNI_FeedImageFetchClient_SendRequest(
    const std::string& url,
    JavaRef<JImageFetchClient_HttpResponseConsumer> j_response_callback) {
  // Keep the callback as a ScopedJavaGlobalRef to enable binding it for use
  // with OnFetchFinished.
  jni_zero::ScopedJavaGlobalRef<JImageFetchClient_HttpResponseConsumer>
      callback(j_response_callback);

  FeedApi* stream = GetFeedStream();
  if (!stream) {
    OnFetchFinished(std::move(callback), {});
    return 0;
  }

  return stream
      ->FetchImage(GURL(url),
                   base::BindOnce(&OnFetchFinished, std::move(callback)))
      .GetUnsafeValue();
}

static void JNI_FeedImageFetchClient_Cancel(int32_t j_request_id) {
  FeedApi* stream = GetFeedStream();
  if (!stream)
    return;

  stream->CancelImageFetch(ImageFetchId::FromUnsafeValue(j_request_id));
}

}  // namespace feed

DEFINE_JNI(FeedImageFetchClient)
