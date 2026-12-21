// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DATA_SHARING_DATA_SHARING_SERVICE_FACTORY_BRIDGE_H_
#define CHROME_BROWSER_DATA_SHARING_DATA_SHARING_SERVICE_FACTORY_BRIDGE_H_

#include "chrome/browser/profiles/profile.h"
#include "components/data_sharing/public/service_jni/DataSharingSDKDelegate_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace data_sharing {

class DataSharingServiceFactoryBridge {
 public:
  DataSharingServiceFactoryBridge();
  ~DataSharingServiceFactoryBridge();

  static jni_zero::ScopedJavaLocalRef<JDataSharingSDKDelegate>
  CreateJavaSDKDelegate(Profile* profile);
};

}  // namespace data_sharing

#endif  // CHROME_BROWSER_DATA_SHARING_DATA_SHARING_SERVICE_FACTORY_BRIDGE_H_
