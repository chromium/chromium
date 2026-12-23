// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/tab_state_storage_service_factory.h"

#include <memory>
#include <optional>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "chrome/browser/android/tab_state_storage_service_android.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab/jni_headers/TabStateStorageServiceFactory_jni.h"
#include "chrome/browser/tab/restore_entity_tracker.h"
#include "chrome/browser/tab/tab_state_storage_service.h"
#include "chrome/browser/tab/tab_storage_packager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "third_party/jni_zero/jni_zero.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/android/restore_entity_tracker_android.h"
#include "chrome/browser/android/tab_storage_packager_android.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace tabs {

namespace {

#if BUILDFLAG(IS_ANDROID)
// Current persistent store migration manager version. Must be kept in sync
// with PersistentStoreMigrationManagerImpl#MANAGER_VERSION; a mismatch razes
// TabDB during schema initialization.
// LINT.IfChange(PersistentStoreManagerVersion)
constexpr int kPersistentStoreManagerVersion = 5;
// LINT.ThenChange(//chrome/android/java/src/org/chromium/chrome/browser/app/tabmodel/PersistentStoreMigrationManagerImpl.java:PersistentStoreManagerVersion)
#endif  // BUILDFLAG(IS_ANDROID)

RestoreEntityTrackerFactory GetRestoreEntityTrackerFactory() {
#if BUILDFLAG(IS_ANDROID)
  return base::BindRepeating(
      [](OnTabAssociation on_tab_associated,
         OnCollectionAssociation on_collection_associated)
          -> std::unique_ptr<RestoreEntityTracker> {
        return std::make_unique<RestoreEntityTrackerAndroid>(
            on_tab_associated, on_collection_associated);
      });
#else
  return base::BindRepeating(
      [](OnTabAssociation,
         OnCollectionAssociation) -> std::unique_ptr<RestoreEntityTracker> {
        return nullptr;
      });
#endif  // !BUILDFLAG(IS_ANDROID)
}

}  // namespace

static jni_zero::ScopedJavaLocalRef<JTabStateStorageService>
JNI_TabStateStorageServiceFactory_GetForProfile(Profile* profile) {
  CHECK(profile);
  TabStateStorageService* service =
      TabStateStorageServiceFactory::GetForProfile(profile);
  CHECK(service);
  return TabStateStorageServiceAndroid::GetJavaObject(service);
}

// static
TabStateStorageServiceFactory* TabStateStorageServiceFactory::GetInstance() {
  static base::NoDestructor<TabStateStorageServiceFactory> instance;
  return instance.get();
}

// static
TabStateStorageService* TabStateStorageServiceFactory::GetForProfile(
    Profile* profile) {
  CHECK(profile);
  return static_cast<TabStateStorageService*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

TabStateStorageServiceFactory::TabStateStorageServiceFactory()
    : ProfileKeyedServiceFactory(
          "TabStateStorageService",
          ProfileSelections::Builder()
              // The incognito model does not have a profile until after the
              // first incognito tab is created. If no incognito tabs were
              // restored then incognito operations need to be deferred until
              // the incognito model is created.
              .WithRegular(ProfileSelection::kRedirectedToOriginal)
              .Build()) {}

TabStateStorageServiceFactory::~TabStateStorageServiceFactory() = default;

std::unique_ptr<KeyedService>
TabStateStorageServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  CHECK(context, base::NotFatalUntil::M161);

  Profile* profile = static_cast<Profile*>(context);
  std::unique_ptr<TabStoragePackager> packager;
  bool support_off_the_record_data = true;
  std::optional<int> expected_client_version;
#if BUILDFLAG(IS_ANDROID)
  packager = std::make_unique<TabStoragePackagerAndroid>(profile);
  expected_client_version = kPersistentStoreManagerVersion;
#endif
  return std::make_unique<TabStateStorageService>(
      profile->GetPath(), support_off_the_record_data, std::move(packager),
      GetRestoreEntityTrackerFactory(), expected_client_version);
}

}  // namespace tabs

DEFINE_JNI(TabStateStorageServiceFactory)
