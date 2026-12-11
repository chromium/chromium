// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/feed/android/feed_service_bridge.h"

#include <vector>

#include "base/android/jni_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/android/scoped_java_ref.h"
#include "base/check_op.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/feed/feed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "components/feed/core/v2/config.h"
#include "components/feed/core/v2/public/feed_api.h"
#include "components/feed/core/v2/public/feed_service.h"
#include "components/metrics/metrics_service.h"
#include "components/prefs/pref_service.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/feed/android/jni_headers/FeedServiceBridge_jni.h"

namespace feed {

static bool JNI_FeedServiceBridge_IsEnabled(JNIEnv* env, Profile* profile) {
  if (!profile) {
    return false;
  }
  return FeedService::IsEnabled(*profile->GetPrefs());
}

static void JNI_FeedServiceBridge_Startup(JNIEnv* env, Profile* profile) {
  if (!profile) {
    return;
  }
  // Trigger creation of FeedService, since we need to handle certain browser
  // events, like sign-in/sign-out, even if the Feed isn't visible.
  FeedServiceFactory::GetForBrowserContext(profile);
}

static int JNI_FeedServiceBridge_GetLoadMoreTriggerLookahead(JNIEnv* env) {
  return GetFeedConfig().load_more_trigger_lookahead;
}

static int JNI_FeedServiceBridge_GetLoadMoreTriggerScrollDistanceDp(
    JNIEnv* env) {
  return GetFeedConfig().load_more_trigger_scroll_distance_dp;
}

static int64_t JNI_FeedServiceBridge_GetReliabilityLoggingId(JNIEnv* env) {
  return FeedServiceBridge::GetReliabilityLoggingId();
}

static void JNI_FeedServiceBridge_ReportOtherUserAction(JNIEnv* env,
                                                        Profile* profile,
                                                        int32_t action) {
  if (!profile) {
    return;
  }
  FeedService* service = FeedServiceFactory::GetForBrowserContext(profile);
  if (!service) {
    return;
  }
  FeedApi* api = service->GetStream();
  if (!api) {
    return;
  }
  api->ReportOtherUserAction(static_cast<FeedUserActionType>(action));
}

static bool JNI_FeedServiceBridge_IsSignedIn(JNIEnv* env, Profile* profile) {
  if (!profile) {
    return false;
  }
  FeedService* service = FeedServiceFactory::GetForBrowserContext(profile);
  if (!service) {
    return false;
  }
  return service->IsSignedIn();
}

std::string FeedServiceBridge::GetLanguageTag() {
  JNIEnv* env = base::android::AttachCurrentThread();
  return Java_FeedServiceBridge_getLanguageTag(env);
}

DisplayMetrics FeedServiceBridge::GetDisplayMetrics() {
  JNIEnv* env = base::android::AttachCurrentThread();
  std::vector<double> numbers;
  base::android::JavaDoubleArrayToDoubleVector(
      env, Java_FeedServiceBridge_getDisplayMetrics(env), &numbers);
  CHECK_EQ(3UL, numbers.size(), base::NotFatalUntil::M161);
  DisplayMetrics result;
  result.density = numbers[0];
  result.width_pixels = numbers[1];
  result.height_pixels = numbers[2];
  return result;
}

void FeedServiceBridge::ClearAll(Profile& profile) {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_FeedServiceBridge_clearAll(env, &profile);
}

void FeedServiceBridge::PrefetchImage(const GURL& url) {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_FeedServiceBridge_prefetchImage(env, url.spec());
}

uint64_t FeedServiceBridge::GetReliabilityLoggingId() {
  // TODO(crbug.com/40254448): Pass Profile from xsurface instead of using
  // GetLastUsedProfile().
  PrefService* profile_prefs = ProfileManager::GetLastUsedProfile()->GetPrefs();
  if (!g_browser_process->metrics_service()) {
    // If for some reason we don't have the metrics client ID, an ID based only
    // on the random "salt" will be generated.
    return FeedService::GetReliabilityLoggingId(/*metrics_id=*/std::string(),
                                                profile_prefs);
  }
  return FeedService::GetReliabilityLoggingId(
      g_browser_process->metrics_service()->GetClientId(), profile_prefs);
}

}  // namespace feed

DEFINE_JNI(FeedServiceBridge)
