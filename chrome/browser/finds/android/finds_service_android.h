// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_FINDS_ANDROID_FINDS_SERVICE_ANDROID_H_
#define CHROME_BROWSER_FINDS_ANDROID_FINDS_SERVICE_ANDROID_H_

#include "base/memory/raw_ptr.h"
#include "base/supports_user_data.h"
#include "chrome/browser/finds/android/jni_headers/FindsService_shared_jni.h"
#include "chrome/browser/finds/core/finds_service.h"
#include "third_party/jni_zero/jni_zero.h"

namespace finds {

// Android bridge for FindsService. This class observes the C++ FindsService and
// forwards notifications to its Java counterpart.
class FindsServiceAndroid : public FindsService::Observer,
                            public base::SupportsUserData::Data {
 public:
  static void CheckAreFindsNotificationsEnabledAndroid(
      base::OnceCallback<void(bool)> callback);

  explicit FindsServiceAndroid(FindsService* service);
  ~FindsServiceAndroid() override;

  FindsServiceAndroid(const FindsServiceAndroid&) = delete;
  FindsServiceAndroid& operator=(const FindsServiceAndroid&) = delete;

  // FindsService::Observer implementation:
  void OnOptInCriteriaFulfilled() override;

  // JNI method called by Java to potentially reschedule pending notifications.
  void MaybeRescheduleNotifications();

  jni_zero::ScopedJavaLocalRef<JFindsService> GetJavaObject();

 private:
  raw_ptr<FindsService> service_;
  jni_zero::ScopedJavaGlobalRef<JFindsService> java_ref_;
};

}  // namespace finds

#endif  // CHROME_BROWSER_FINDS_ANDROID_FINDS_SERVICE_ANDROID_H_
