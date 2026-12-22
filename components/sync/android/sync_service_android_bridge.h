// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_ANDROID_SYNC_SERVICE_ANDROID_BRIDGE_H_
#define COMPONENTS_SYNC_ANDROID_SYNC_SERVICE_ANDROID_BRIDGE_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "components/sync/android/jni_headers/SyncServiceImpl_shared_jni.h"
#include "components/sync/android/jni_headers/SyncService_shared_jni.h"
#include "components/sync/service/sync_service_observer.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "third_party/jni_zero/jni_zero.h"

namespace signin {
class IdentityManager;
}  // namespace signin

namespace syncer {

class SyncService;

// Forwards calls from SyncServiceImpl.java to the native SyncService and
// back. Instead of directly implementing JNI free functions, this class is used
// so it can manage the lifetime of objects like SyncServiceObserver.
// Note that on Android, there's only a single profile, a single native
// SyncService, and therefore a single instance of this class.
// Must only be accessed from the UI thread.
class SyncServiceAndroidBridge : public SyncServiceObserver {
 public:
  static SyncService* FromJavaObject(
      jni_zero::JavaRef<JSyncService> j_sync_service);

  // `native_sync_service` and `identity_manager` must be non-null and outlive
  // this object.
  SyncServiceAndroidBridge(SyncService* native_sync_service,
                           signin::IdentityManager* identity_manager);
  ~SyncServiceAndroidBridge() override;

  SyncServiceAndroidBridge(const SyncServiceAndroidBridge&) = delete;
  SyncServiceAndroidBridge& operator=(const SyncServiceAndroidBridge&) = delete;

  jni_zero::ScopedJavaLocalRef<JSyncService> GetJavaObject();

  // SyncServiceObserver:
  void OnStateChanged(SyncService* sync) override;
  void OnSyncShutdown(SyncService* sync) override;

  // Please keep all methods below in the same order as the @NativeMethods in
  // SyncServiceImpl.java.
  void AcknowledgeBookmarksLimitExceededError(int32_t source);
  bool IsSyncDisabledByEnterprisePolicy();
  bool IsEngineInitialized();
  std::vector<int32_t> GetActiveDataTypes();
  std::vector<int32_t> GetSelectedTypes();
  void GetTypesWithUnsyncedData(
      JNIEnv* env,
      jni_zero::JavaRef<JCallback<JSet<JInteger>>> callback);
  void GetLocalDataDescriptions(
      JNIEnv* env,
      const std::vector<int32_t>& types,
      jni_zero::JavaRef<JCallback<JHashMap<JInteger, JLocalDataDescription>>>
          callback);
  void TriggerLocalDataMigration(const std::vector<int32_t>& types);
  bool IsTypeManagedByPolicy(int32_t type);
  bool IsTypeManagedByCustodian(int32_t type);
  void SetSelectedType(int32_t type, bool is_type_on);
  bool IsCustomPassphraseAllowed();
  bool IsEncryptEverythingEnabled();
  bool IsPassphraseRequiredForPreferredDataTypes();
  bool IsTrustedVaultKeyRequired();
  bool IsTrustedVaultKeyRequiredForPreferredDataTypes();
  bool IsTrustedVaultRecoverabilityDegraded();
  bool IsUsingExplicitPassphrase();
  int32_t GetPassphraseType();
  int32_t GetTransportState();
  int32_t GetUserActionableError();
  void SetEncryptionPassphrase(const std::string& passphrase);
  bool SetDecryptionPassphrase(const std::string& passphrase);
  // Returns 0 if there's no passphrase time.
  int64_t GetExplicitPassphraseTime();
  void GetAllNodes(JNIEnv* env,
                   jni_zero::JavaRef<JCallback<JJSONArray>> callback);
  GoogleServiceAuthError GetAuthError();
  jni_zero::ScopedJavaLocalRef<JCoreAccountInfo> GetAccountInfo(JNIEnv* env);
  bool IsPassphrasePromptMutedForCurrentProductVersion();
  void MarkPassphrasePromptMutedForCurrentProductVersion();
  bool ShouldOfferTrustedVaultOptIn();
  void TriggerRefresh();
  // Returns a timestamp for when a sync was last executed. The return value is
  // the internal value of base::Time.
  int64_t GetLastSyncedTimeForDebugging();
  void KeepAccountSettingsPrefsOnlyForUsers(
      const std::vector<std::string>& gaia_id_strings);

 private:
  // A reference to the sync service for this profile.
  const raw_ptr<SyncService> native_sync_service_;

  // Java-side SyncServiceImpl object.
  jni_zero::ScopedJavaGlobalRef<JSyncServiceImpl> java_ref_;
};

}  // namespace syncer

namespace jni_zero {

template <>
struct FromJniTrait<syncer::SyncService*, JSyncService> {
  static syncer::SyncService* Convert(JavaRef<JSyncService> obj) {
    return syncer::SyncServiceAndroidBridge::FromJavaObject(obj);
  }
};

}  // namespace jni_zero

#endif  // COMPONENTS_SYNC_ANDROID_SYNC_SERVICE_ANDROID_BRIDGE_H_
