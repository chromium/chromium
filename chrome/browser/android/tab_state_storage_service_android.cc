// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/tab_state_storage_service_android.h"

#include <memory>
#include <tuple>
#include <utility>
#include <vector>

#include "base/android/callback_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_bytebuffer.h"
#include "base/android/jni_string.h"
#include "base/android/token_android.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/token.h"
#include "chrome/browser/android/storage_loaded_data_android.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/tab/protocol/tab_state.pb.h"
#include "chrome/browser/tab/storage_id.h"
#include "chrome/browser/tab/storage_id_mapping.h"
#include "chrome/browser/tab/storage_loaded_data.h"
#include "chrome/browser/tab/tab_group_collection_data.h"
#include "chrome/browser/tab/tab_state_storage_backend.h"
#include "chrome/browser/tab/tab_state_storage_service.h"
#include "chrome/browser/tab/tab_storage_util.h"
#include "components/tabs/public/direct_child_walker.h"
#include "components/tabs/public/tab_strip_collection.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/tab/jni_headers/TabStateStorageService_jni.h"

using jni_zero::ScopedJavaGlobalRef;
using jni_zero::ScopedJavaLocalRef;

namespace tabs {

namespace {

// Runs on the background DB sequence (chained via `.Then(...)` in
// `TabStateStorageBackend::LoadAllNodes`) so JNI object and direct `ByteBuffer`
// allocations happen off the UI thread, returning a `base::OnceClosure` to run
// on the UI thread via `TabStateStorageBackend::OnLoadDone` (guarded by
// `WeakPtr`).
// TODO(crbug.com/582296321): Explore centralizing StorageLoadedData lifecycle
// and background marshalling in the backend/service instead of callback-scoped
// cleanup.
base::OnceClosure BuildStorageLoadedDataAndroidOnDBThread(
    ScopedJavaGlobalRef<JCallback<JStorageLoadedData>> j_loaded_data_callback,
    std::unique_ptr<StorageLoadedData> loaded_data) {
  CHECK(loaded_data);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ScopedJavaGlobalRef<JStorageLoadedData> j_data(
      StorageLoadedDataAndroid::CreateJavaObject(env, std::move(loaded_data)));
  // Java `StorageLoadedData.mNativePtr` (`JniUniquePtr`) is the single owner of
  // `StorageLoadedDataAndroid` (with `LifetimeAssert`). Because Java has not
  // received `j_data` until the UI-thread reply runs, `cleanup_on_cancel`
  // invokes `StorageLoadedData#destroy()` to delete the owned C++ peer if the
  // reply closure is cancelled before running (e.g. `TabStateStorageBackend`
  // teardown). On normal UI delivery, `cleanup.Release()` disarms it and
  // `RunObjectCallbackAndroid` hands ownership to the Java callback.
  base::ScopedClosureRunner cleanup_on_cancel(
      base::BindOnce(&StorageLoadedDataAndroid::DestroyJavaObject, j_data));
  return base::BindOnce(
      [](ScopedJavaGlobalRef<JCallback<JStorageLoadedData>> callback,
         ScopedJavaGlobalRef<JStorageLoadedData> data,
         base::ScopedClosureRunner cleanup) {
        std::ignore = cleanup.Release();
        base::android::RunObjectCallbackAndroid(callback, data);
      },
      std::move(j_loaded_data_callback), std::move(j_data),
      std::move(cleanup_on_cancel));
}

// Recursively crawls the entire tree and retrieves storage ids for all nodes.
class CollectionStorageIdCrawler : public DirectChildWalker::Processor {
 public:
  explicit CollectionStorageIdCrawler(StorageIdMapping& mapping,
                                      std::vector<StorageId>& ids)
      : mapping_(mapping), ids_(ids) {}

  void ProcessTab(const TabInterface* tab) override {
    StorageId id = mapping_.get().GetStorageId(tab);
    ids_->push_back(id);
  }

  void ProcessCollection(const TabCollection* collection) override {
    StorageId id = mapping_.get().GetStorageId(collection);
    ids_->push_back(id);

    DirectChildWalker walker(collection, this);
    walker.Walk();
  }

 private:
  raw_ref<StorageIdMapping> mapping_;
  raw_ref<std::vector<StorageId>> ids_;
};

}  // namespace

using ScopedBatchAndroid = TabStateStorageServiceAndroid::ScopedBatchAndroid;

ScopedBatchAndroid::ScopedBatchAndroid(
    TabStateStorageService::ScopedBatch batch)
    : batch(std::move(batch)) {}

ScopedBatchAndroid::~ScopedBatchAndroid() = default;

TabStateStorageServiceAndroid::TabStateStorageServiceAndroid(
    TabStateStorageService* tab_state_storage_service)
    : tab_state_storage_service_(tab_state_storage_service) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_obj_.Reset(Java_TabStateStorageService_create(
      env, reinterpret_cast<intptr_t>(this)));
  observation_.Observe(tab_state_storage_service_);
}

TabStateStorageServiceAndroid::~TabStateStorageServiceAndroid() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_TabStateStorageService_clearNativePtr(env, java_obj_);
}

void TabStateStorageServiceAndroid::BoostPriority() {
  tab_state_storage_service_->BoostPriority();
}

void TabStateStorageServiceAndroid::Save(TabAndroid* tab) {
  tab_state_storage_service_->Save(tab);
}

void TabStateStorageServiceAndroid::SaveWithMetadata(
    const std::string& window_tag,
    bool is_off_the_record,
    TabAndroid* tab) {
  tab_state_storage_service_->Save(window_tag, is_off_the_record, tab);
}

void TabStateStorageServiceAndroid::LoadAllData(
    const std::string& window_tag,
    bool is_off_the_record,
    jni_zero::JavaRef<jobject> j_loaded_data_callback) {
  tab_state_storage_service_->LoadAllNodes(
      window_tag, is_off_the_record,
      base::BindOnce(&BuildStorageLoadedDataAndroidOnDBThread,
                     ScopedJavaGlobalRef<JCallback<JStorageLoadedData>>(
                         j_loaded_data_callback)));
}

void TabStateStorageServiceAndroid::CountTabsForWindow(
    const std::string& window_tag,
    bool is_off_the_record,
    base::OnceCallback<void(int)> count_callback) {
  tab_state_storage_service_->CountTabsForWindow(window_tag, is_off_the_record,
                                                 std::move(count_callback));
}

void TabStateStorageServiceAndroid::ClearState() {
  auto scoped_batch = tab_state_storage_service_->CreateScopedBatch();
  tab_state_storage_service_->ClearAllWindows();
  tab_state_storage_service_->ClearAllDivergenceWindows();
}

void TabStateStorageServiceAndroid::ClearWindow(const std::string& window_tag) {
  auto scoped_batch = tab_state_storage_service_->CreateScopedBatch();
  tab_state_storage_service_->ClearWindow(window_tag);
  tab_state_storage_service_->ClearDivergenceWindow(window_tag);
}

void TabStateStorageServiceAndroid::ClearAllWindowsExcept(
    const std::vector<std::string>& window_tags) {
  auto scoped_batch = tab_state_storage_service_->CreateScopedBatch();
  tab_state_storage_service_->ClearAllWindowsExcept(window_tags);
}

void TabStateStorageServiceAndroid::ClearWindowWithOtrStatus(
    const std::string& window_tag,
    bool is_off_the_record) {
  std::vector<StorageId> ids;
  auto scoped_batch = tab_state_storage_service_->CreateScopedBatch();
  tab_state_storage_service_->ClearNodesForWindowExcept(window_tag,
                                                        is_off_the_record, ids);
  tab_state_storage_service_->ClearDivergentNodesForWindow(window_tag,
                                                           is_off_the_record);
}

void TabStateStorageServiceAndroid::ClearUnusedNodesForWindow(
    const std::string& window_tag,
    bool is_off_the_record,
    const TabStripCollection* collection) {
  std::vector<StorageId> ids;

  if (collection) {
    ids.push_back(tab_state_storage_service_->GetStorageId(collection));
    CollectionStorageIdCrawler crawler(*tab_state_storage_service_, ids);

    DirectChildWalker walker(collection, &crawler);
    walker.Walk();
  }

  // We do not need to clear the divergence window since divergent nodes will
  // never remain when this method is called.
  tab_state_storage_service_->ClearNodesForWindowExcept(window_tag,
                                                        is_off_the_record, ids);
}

void TabStateStorageServiceAndroid::PrintAll() {
#if defined(NDEBUG)
  tab_state_storage_service_->PrintAll();
#endif
}

jni_zero::JniUniquePtr<ScopedBatchAndroid>
TabStateStorageServiceAndroid::CreateBatch() {
  return jni_zero::MakeUnique<ScopedBatchAndroid>(
      tab_state_storage_service_->CreateScopedBatch());
}

void TabStateStorageServiceAndroid::SetKey(const std::string& window_tag,
                                           std::vector<uint8_t> key) {
  tab_state_storage_service_->SetKey(window_tag, std::move(key));
}

void TabStateStorageServiceAndroid::RemoveKey(const std::string& window_tag) {
  tab_state_storage_service_->RemoveKey(window_tag);
}

ScopedJavaLocalRef<jbyteArray> TabStateStorageServiceAndroid::GenerateKey(
    JNIEnv* env,
    const std::string& window_tag) {
  auto key = tab_state_storage_service_->GenerateKey(window_tag);
  return base::android::ToJavaByteArray(env, key);
}

ScopedJavaLocalRef<jobject> TabStateStorageServiceAndroid::GetJavaObject() {
  return ScopedJavaLocalRef<jobject>(java_obj_);
}

void TabStateStorageServiceAndroid::OnDatabaseRazed() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_TabStateStorageService_onDatabaseRazed(env, java_obj_);
}

void TabStateStorageServiceAndroid::OnDatabaseRecovered() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_TabStateStorageService_onDatabaseRecovered(env, java_obj_);
}

// This function is declared in tab_state_storage_service.h and
// should be linked in to any binary using
// TabStateStorageService::GetJavaObject.
// static
ScopedJavaLocalRef<jobject> TabStateStorageService::GetJavaObject(
    TabStateStorageService* tab_state_storage_service) {
  TabStateStorageServiceAndroid* service_android =
      static_cast<TabStateStorageServiceAndroid*>(
          tab_state_storage_service->GetUserData(
              kTabStateStorageServiceAndroidKey));
  if (!service_android) {
    service_android =
        new TabStateStorageServiceAndroid(tab_state_storage_service);
    tab_state_storage_service->SetUserData(kTabStateStorageServiceAndroidKey,
                                           base::WrapUnique(service_android));
  }
  return service_android->GetJavaObject();
}

}  // namespace tabs

DEFINE_JNI(TabStateStorageService)
