// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_DATA_SHARING_PUBLIC_DATA_SHARING_UI_DELEGATE_H_
#define COMPONENTS_DATA_SHARING_PUBLIC_DATA_SHARING_UI_DELEGATE_H_

#include "build/build_config.h"
#include "components/data_sharing/public/share_url_interception_context.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/data_sharing/public/service_jni/DataSharingUIDelegate_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"
#endif  // BUILDFLAG(IS_ANDROID)

class GURL;

namespace data_sharing {

// An interface for the data sharing service to communicate with UI elements.
class DataSharingUIDelegate {
 public:
  DataSharingUIDelegate() = default;
  virtual ~DataSharingUIDelegate() = default;

  // Handle the intercepted URL to show relevant data sharing group information.
  virtual void HandleShareURLIntercepted(
      const GURL& url,
      std::unique_ptr<ShareURLInterceptionContext> context) = 0;

#if BUILDFLAG(IS_ANDROID)
  // Returns a Java object of the type DataSharingService for the given
  // DataSharingService.
  virtual jni_zero::ScopedJavaLocalRef<JDataSharingUIDelegate>
  GetJavaObject() = 0;
#endif  // BUILDFLAG(IS_ANDROID)
};

}  // namespace data_sharing

#endif  // COMPONENTS_DATA_SHARING_PUBLIC_DATA_SHARING_UI_DELEGATE_H_
