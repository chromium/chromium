// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/initialize_feature_list_android.h"

#include "base/allocator/partition_alloc_support.h"
#include "base/android/background_thread_pool_field_trial.h"
#include "base/profiler/thread_group_profiler.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/threading/platform_thread.h"
#include "chrome/browser/metrics/chrome_feature_list_creator.h"
#include "chrome/browser/startup_data.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/profiler/chrome_thread_group_profiler_client.h"
#include "content/public/browser/startup_helper.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/base_module_jni/InitializeFeatureList_jni.h"
#include "chrome/android/chrome_jni_headers/ProcessInitializationHandler_jni.h"

namespace {

bool did_init_local_state_early = false;
bool did_init_feature_list = false;

void InitializeLocalStateEarly() {
  CHECK(!did_init_local_state_early);
  chrome::RegisterPathProvider();
  // Must run before ThreadPoolInstance::Create() and ReconfigureEarlyish()
  // read the cached trial configuration.
  base::android::BackgroundThreadPoolFieldTrial::Initialize();
  // The ThreadGroupProfiler client must be set before thread pool is created.
  base::ThreadGroupProfiler::SetClient(
      std::make_unique<ChromeThreadGroupProfilerClient>());
  base::ThreadPoolInstance::Create(
      "Browser", base::ThreadPoolInstance::RecordLockContention::kEnabled);
  // No specified process type means this is the Browser process.
  base::allocator::PartitionAllocSupport::Get()->ReconfigureEarlyish("");
  // Register the TaskExecutor for posting task to the BrowserThreads. It is
  // incorrect to post to a BrowserThread before this point. This instantiates
  // and binds the MessageLoopForUI on the main thread (but it's only labeled
  // as BrowserThread::UI in BrowserMainLoop::CreateMainMessageLoop).
  content::CreateBrowserTaskExecutor();
  ChromeFeatureListCreator* chrome_feature_list_creator =
      ChromeFeatureListCreator::GetInstance();
  chrome_feature_list_creator->CreateVariationsIdsProvider();
  chrome_feature_list_creator->CreatePrefService();
  did_init_local_state_early = true;
}

}  // namespace

namespace variations::android {

static void JNI_InitializeFeatureList_InitializeLocalState() {
  InitializeLocalStateEarly();
}

static void JNI_InitializeFeatureList_InitializeFeatureList() {
  InitializeLocalStateEarly();
  EnsureFeatureListInitialized();
}

bool DidInitLocalStateEarly() {
  return did_init_local_state_early;
}

void EnsureFeatureListInitialized() {
  CHECK(did_init_local_state_early);
  if (did_init_feature_list) {
    // FeatureList was already created early in attachBaseContext(). Ensure the
    // locale did not change before ChromeMainDelegate::PostEarlyInitialization
    // calls LoadLocalState() and VariationsService::EnsureLocaleEquals().
    ProcessInitializationHandlerJni::maybeTerminateForLocaleChange(
        jni_zero::AttachCurrentThread(), /*forceKill=*/true);
    return;
  }
  ChromeFeatureListCreator::GetInstance()->CreateFeatureList();

  // Re-evaluate feature state now that FeatureList has been initialized, as
  // the task executor was created before FeatureList and could not access
  // Finch/field trial configurations.
  content::PostFeatureListInit();

  // Initialize PlatformThread features before starting the ThreadPool so the
  // worker threads pick up the configured priorities and affinity.
  base::PlatformThread::InitializeFeatures();

  // The FeatureList needs to be created before starting the ThreadPool.
  content::StartThreadPool();

  // No specified process type means this is the Browser process.
  base::allocator::PartitionAllocSupport::Get()
      ->ReconfigureAfterFeatureListInit("");
  base::allocator::PartitionAllocSupport::Get()->ReconfigureAfterTaskRunnerInit(
      "");

  did_init_feature_list = true;

  StartupData::StartPreloadingProfilePrefs();
}

}  // namespace variations::android

DEFINE_JNI(InitializeFeatureList)
