// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/logging.h"
#include "chrome/browser/feed/android/jni_translation.h"
#include "chrome/browser/feed/feed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "components/feed/core/proto/v2/ui.pb.h"
#include "components/feed/core/v2/public/feed_api.h"
#include "components/feed/core/v2/public/feed_service.h"
#include "components/variations/variations_ids_provider.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/feed/android/jni_headers/FeedProcessScopeDependencyProvider_jni.h"

namespace feed {
namespace android {

static void JNI_FeedProcessScopeDependencyProvider_ProcessViewAction(
    JNIEnv* env,
    Profile* profile,
    jni_zero::JavaRef<JArray<int8_t>> action_data,
    jni_zero::JavaRef<JArray<int8_t>> logging_parameters) {
  if (!profile) {
    return;
  }
  FeedService* service = FeedServiceFactory::GetForBrowserContext(profile);
  if (!service) {
    return;
  }
  std::string action_data_string;
  base::android::JavaByteArrayToString(env, action_data, &action_data_string);

  service->GetStream()->ProcessViewAction(
      action_data_string, ToNativeLoggingParameters(env, logging_parameters));
}

static jni_zero::ScopedJavaLocalRef<JArray<int32_t>>
JNI_FeedProcessScopeDependencyProvider_GetExperimentIds(JNIEnv* env) {
  auto* variations_ids_provider =
      variations::VariationsIdsProvider::GetInstance();
  CHECK(variations_ids_provider != nullptr, base::NotFatalUntil::M161);

  // Include the experiment IDs from Finch.
  std::vector<int> experiment_ids =
      variations_ids_provider->GetVariationsVectorForWebPropertiesKeys();

  // Include the synthetic experiment IDs sent by the server.
  FeedService* service = FeedServiceFactory::GetForBrowserContext(
      ProfileManager::GetLastUsedProfile());
  if (service) {
    const Experiments& experiments = service->GetExperiments();
    for (const auto& e : experiments) {
      for (const auto& g : e.second) {
        experiment_ids.push_back(g.experiment_id);
      }
    }
  }

  return base::android::ToJavaIntArray(env, experiment_ids);
}

static jni_zero::ScopedJavaLocalRef<JArray<int8_t>>
JNI_FeedProcessScopeDependencyProvider_GetFeedLaunchCuiMetadata(JNIEnv* env) {
  std::string feed_launch_cui_metadata;
  FeedService* service = FeedServiceFactory::GetForBrowserContext(
      ProfileManager::GetLastUsedProfile());
  if (service) {
    feed_launch_cui_metadata = service->GetFeedLaunchCuiMetadata();
  }
  return base::android::ToJavaByteArray(env, feed_launch_cui_metadata);
}

}  // namespace android
}  // namespace feed

DEFINE_JNI(FeedProcessScopeDependencyProvider)
