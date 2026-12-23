// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/offline_items_collection/offline_content_aggregator_factory.h"

#include "chrome/browser/android/profile_key_util.h"
#include "chrome/browser/offline_pages/android/downloads/offline_page_download_bridge.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_key.h"
#include "components/offline_items_collection/core/android/offline_content_aggregator_bridge.h"
#include "components/offline_items_collection/core/offline_content_aggregator.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/download/android/jni_headers/OfflineContentAggregatorFactory_jni.h"

// Takes a Java Profile and returns a Java OfflineContentAggregatorBridge.
static jni_zero::ScopedJavaLocalRef<JOfflineContentProvider>
JNI_OfflineContentAggregatorFactory_GetOfflineContentAggregator() {
  ProfileKey* profile_key = ::android::GetLastUsedRegularProfileKey();
  CHECK(profile_key, base::NotFatalUntil::M161);
  offline_items_collection::OfflineContentAggregator* aggregator =
      OfflineContentAggregatorFactory::GetInstance()->GetForKey(profile_key);
  offline_pages::android::OfflinePageDownloadBridge::EnsureInitialized(
      profile_key);
  // `OfflineContentAggregatorBridge` implements `OfflineContentProvider`; JNI
  // mirror types have a flat hierarchy.
  return offline_items_collection::android::OfflineContentAggregatorBridge::
      GetBridgeForOfflineContentAggregator(aggregator)
          .As<JOfflineContentProvider>();
}

DEFINE_JNI(OfflineContentAggregatorFactory)
