// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_STORAGE_COLLECTION_SYNCHRONIZER_ANDROID_H_
#define CHROME_BROWSER_ANDROID_STORAGE_COLLECTION_SYNCHRONIZER_ANDROID_H_

#include <jni.h>

#include "base/functional/callback_forward.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab/jni_headers/StorageCollectionSynchronizer_shared_jni.h"
#include "chrome/browser/tab/storage_collection_synchronizer.h"
#include "chrome/browser/tab/tab_state_storage_service.h"
#include "components/tabs/public/tab_strip_collection.h"
#include "third_party/jni_zero/jni_zero.h"

namespace tabs {

// Android wrapper for StorageCollectionSynchronizer.
class StorageCollectionSynchronizerAndroid {
 public:
  StorageCollectionSynchronizerAndroid(Profile* profile,
                                       tabs::TabStripCollection* collection);
  ~StorageCollectionSynchronizerAndroid();

  StorageCollectionSynchronizerAndroid(
      const StorageCollectionSynchronizerAndroid&) = delete;
  StorageCollectionSynchronizerAndroid& operator=(
      const StorageCollectionSynchronizerAndroid&) = delete;

  void SaveStructureSnapshot(bool clear_unused_nodes,
                             base::OnceClosure callback);
  void FlushPendingStructureSnapshot();
  void CancelRestore();

  void ConsumeRestoreOrchestratorFactory(
      JNIEnv* env,
      jni_zero::JavaRef<JStorageRestoreOrchestratorFactory> j_object);
  void ConsumeCollectionObserverFactory(
      JNIEnv* env,
      jni_zero::JavaRef<JCollectionStorageObserverFactory> j_object);

 private:
  StorageCollectionSynchronizer synchronizer_;
};

}  // namespace tabs

#endif  // CHROME_BROWSER_ANDROID_STORAGE_COLLECTION_SYNCHRONIZER_ANDROID_H_
