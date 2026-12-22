// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_DATA_SHARING_INTERNAL_ANDROID_DATA_SHARING_NETWORK_LOADER_ANDROID_H_
#define COMPONENTS_DATA_SHARING_INTERNAL_ANDROID_DATA_SHARING_NETWORK_LOADER_ANDROID_H_

#include <stdint.h>

#include <memory>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/supports_user_data.h"
#include "components/data_sharing/internal/jni_headers/DataSharingNetworkLoaderImpl_shared_jni.h"
#include "components/data_sharing/public/data_sharing_network_loader.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "third_party/jni_zero/jni_zero.h"

using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;
using jni_zero::ScopedJavaLocalRef;

namespace data_sharing {
class DataSharingNetworkLoader;

// Helper class responsible for bridging the DataSharingNetworkLoader between
// C++ and Java.
class DataSharingNetworkLoaderAndroid {
 public:
  explicit DataSharingNetworkLoaderAndroid(
      DataSharingNetworkLoader* data_sharing_network_loader);
  ~DataSharingNetworkLoaderAndroid();

  void LoadUrl(JNIEnv* env,
               JavaRef<JGURL> j_url,
               JavaRef<JArray<int8_t>> j_post_data,
               int32_t j_network_annotation_hash_code,
               JavaRef<JCallback<JDataSharingNetworkResult>> j_callback);

  // Gets the java side object.
  ScopedJavaLocalRef<JDataSharingNetworkLoaderImpl> GetJavaObject();

 private:
  // Called when network response is received.
  void OnResponseAvailable(
      ScopedJavaGlobalRef<JCallback<JDataSharingNetworkResult>> j_callback,
      std::unique_ptr<DataSharingNetworkLoader::LoadResult> response);

  // Called to get NetworkTrafficAnnotationTag from RequestType from Server.
  const net::NetworkTrafficAnnotationTag& GetNetworkTrafficAnnotationTag(
      DataSharingNetworkLoader::DataSharingRequestType request_type);

  // A reference to the Java counterpart of this class.  See
  // DataSharingNetworkLoaderImpl.java.
  ScopedJavaGlobalRef<JDataSharingNetworkLoaderImpl> java_obj_;

  // Not owned.
  raw_ptr<DataSharingNetworkLoader> data_sharing_network_loader_;

  base::WeakPtrFactory<DataSharingNetworkLoaderAndroid> weak_ptr_factory_{this};
};

}  // namespace data_sharing

#endif  // COMPONENTS_DATA_SHARING_INTERNAL_ANDROID_DATA_SHARING_NETWORK_LOADER_ANDROID_H_
