// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>
#include <memory>

#include "base/android/callback_android.h"
#include "base/android/jni_array.h"
#include "chrome/browser/feed/feed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "components/feed/core/v2/public/feed_api.h"
#include "components/feed/core/v2/public/feed_service.h"
#include "components/feed/core/v2/public/persistent_key_value_store.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/feed/android/jni_headers/FeedPersistentKeyValueCache_jni.h"

namespace feed {
namespace {
using jni_zero::JavaRef;

std::string JavaByteArrayToString(JNIEnv* env,
                                  JavaRef<JArray<int8_t>> byte_array) {
  std::string result;
  base::android::JavaByteArrayToString(env, byte_array, &result);
  return result;
}

void OnLookupFinished(
    jni_zero::ScopedJavaGlobalRef<JCallback<JArray<int8_t>>> callback,
    PersistentKeyValueStore::Result result) {
  jni_zero::ScopedJavaLocalRef<JArray<int8_t>> j_result;
  if (result.get_result) {
    j_result = base::android::ToJavaByteArray(jni_zero::AttachCurrentThread(),
                                              *result.get_result);
  }
  base::android::RunObjectCallbackAndroid(callback, j_result);
}

void CallRunnable(jni_zero::ScopedJavaGlobalRef<JRunnable> runnable,
                  PersistentKeyValueStore::Result result) {
  if (runnable) {
    jni_zero::RunRunnable(runnable);
  }
}

// TODO(crbug.com/40254448): This cache is held as a process-wide
// (account-level) dependency by xsurface, so it cannot be bound to a single
// Profile. Resolve per-profile once the account scope is keyed by profile.
PersistentKeyValueStore* GetStore() {
  Profile* profile = ProfileManager::GetLastUsedProfile();
  if (!profile)
    return nullptr;

  FeedService* feed_service = FeedServiceFactory::GetForBrowserContext(profile);
  if (!feed_service)
    return nullptr;

  return &feed_service->GetStream()->GetPersistentKeyValueStore();
}

}  // namespace

static void JNI_FeedPersistentKeyValueCache_Lookup(
    JNIEnv* env,
    JavaRef<JArray<int8_t>> j_key,
    JavaRef<JCallback<JArray<int8_t>>> j_response_callback) {
  jni_zero::ScopedJavaGlobalRef<JCallback<JArray<int8_t>>> callback(
      j_response_callback);

  PersistentKeyValueStore* store = GetStore();
  if (!store) {
    OnLookupFinished(std::move(callback), {});
    return;
  }
  return store->Get(JavaByteArrayToString(env, j_key),
                    base::BindOnce(&OnLookupFinished, std::move(callback)));
}

static void JNI_FeedPersistentKeyValueCache_Put(JNIEnv* env,
                                                JavaRef<JArray<int8_t>> j_key,
                                                JavaRef<JArray<int8_t>> j_value,
                                                JavaRef<JRunnable> j_runnable) {
  PersistentKeyValueStore* store = GetStore();
  if (!store) {
    if (j_runnable) {
      jni_zero::RunRunnable(j_runnable);
    }
    return;
  }
  return store->Put(
      JavaByteArrayToString(env, j_key), JavaByteArrayToString(env, j_value),
      base::BindOnce(&CallRunnable,
                     jni_zero::ScopedJavaGlobalRef<JRunnable>(j_runnable)));
}

static void JNI_FeedPersistentKeyValueCache_Evict(
    JNIEnv* env,
    JavaRef<JArray<int8_t>> j_key,
    JavaRef<JRunnable> j_runnable) {
  PersistentKeyValueStore* store = GetStore();
  if (!store) {
    if (j_runnable) {
      jni_zero::RunRunnable(j_runnable);
    }
    return;
  }
  return store->Delete(
      JavaByteArrayToString(env, j_key),
      base::BindOnce(&CallRunnable,
                     jni_zero::ScopedJavaGlobalRef<JRunnable>(j_runnable)));
}

}  // namespace feed

DEFINE_JNI(FeedPersistentKeyValueCache)
