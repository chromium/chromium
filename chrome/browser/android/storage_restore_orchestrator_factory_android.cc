// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/storage_restore_orchestrator_factory_android.h"

#include <jni.h>

#include "base/memory/ptr_util.h"
#include "chrome/browser/android/storage_loaded_data_android.h"
#include "chrome/browser/android/tab_state_storage_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab/storage_loaded_data.h"
#include "components/tabs/public/tab_strip_collection.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
// This JNI header is generated from StorageRestoreOrchestratorFactory.java.
#include "chrome/browser/tab/jni_headers/StorageRestoreOrchestratorFactory_jni.h"

namespace tabs {

static int64_t JNI_StorageRestoreOrchestratorFactory_Build(
    Profile* profile,
    tabs::TabStripCollection* collection,
    StorageLoadedData* loaded_data) {
  TabStateStorageService* service =
      TabStateStorageServiceFactory::GetForProfile(profile);
  StorageRestoreOrchestrator* orchestrator =
      new StorageRestoreOrchestrator(collection, service, loaded_data);
  return reinterpret_cast<intptr_t>(orchestrator);
}

// static
std::unique_ptr<StorageRestoreOrchestrator>
StorageRestoreOrchestratorFactoryAndroid::Build(
    JNIEnv* env,
    jni_zero::JavaRef<JStorageRestoreOrchestratorFactory> obj) {
  CHECK(obj);
  StorageRestoreOrchestrator* orchestrator =
      reinterpret_cast<StorageRestoreOrchestrator*>(
          StorageRestoreOrchestratorFactoryJni::build(env, obj));
  return base::WrapUnique(orchestrator);
}

}  // namespace tabs

DEFINE_JNI(StorageRestoreOrchestratorFactory)
