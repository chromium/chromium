// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DATA_SHARING_ANDROID_DATA_SHARING_UI_DELEGATE_ANDROID_H_
#define CHROME_BROWSER_DATA_SHARING_ANDROID_DATA_SHARING_UI_DELEGATE_ANDROID_H_

#include "base/memory/raw_ptr.h"
#include "base/supports_user_data.h"
#include "chrome/browser/data_sharing/jni_headers/DataSharingUiDelegateAndroid_shared_jni.h"
#include "chrome/browser/profiles/profile.h"
#include "components/data_sharing/public/data_sharing_ui_delegate.h"
#include "components/data_sharing/public/service_jni/DataSharingUIDelegate_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace data_sharing {

// Android side implementation of a DataSharingUIDelegate.
class DataSharingUIDelegateAndroid : public DataSharingUIDelegate {
 public:
  explicit DataSharingUIDelegateAndroid(Profile* profile);
  ~DataSharingUIDelegateAndroid() override;

  // DataSharingUIDelegate implementation.
  void HandleShareURLIntercepted(
      const GURL& url,
      std::unique_ptr<ShareURLInterceptionContext> context) override;

  jni_zero::ScopedJavaLocalRef<JDataSharingUIDelegate> GetJavaObject() override;

 private:
  void LazyInitializeIfNeeded();

  jni_zero::ScopedJavaGlobalRef<JDataSharingUiDelegateAndroid> java_obj_;

  raw_ptr<Profile> profile_ = nullptr;
};

}  // namespace data_sharing

#endif  // CHROME_BROWSER_DATA_SHARING_ANDROID_DATA_SHARING_UI_DELEGATE_ANDROID_H_
