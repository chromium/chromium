// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/management/android_enterprise_info.h"

#include <jni.h>

#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/policy/android/jni_headers/EnterpriseInfo_jni.h"

// Forward declaration
static void JNI_EnterpriseInfo_UpdateNativeOwnedState(JNIEnv* env,
                                                      bool hasDeviceOwnerApp,
                                                      bool hasProfileOwnerApp);

namespace policy {
AndroidEnterpriseInfo::AndroidEnterpriseInfo() = default;
AndroidEnterpriseInfo::~AndroidEnterpriseInfo() = default;

AndroidEnterpriseInfo* AndroidEnterpriseInfo::GetInstance() {
  static base::NoDestructor<AndroidEnterpriseInfo> instance;
  return instance.get();
}

void AndroidEnterpriseInfo::GetAndroidEnterpriseInfoState(
    EnterpriseInfoCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  callback_queue_.push(std::move(callback));

  // If there is already a callback in the queue then that means we're already
  // waiting on a response. No need to initiate another request.
  if (callback_queue_.size() > 1)
    return;

  if (skip_jni_call_for_testing_)
    return;

  Java_EnterpriseInfo_getManagedStateForNative(jni_zero::AttachCurrentThread());
}

void AndroidEnterpriseInfo::ServiceCallbacks(bool device_owned,
                                             bool profile_owned) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Move the queue to a local so that we can handle re-entrancy.
  std::queue<EnterpriseInfoCallback> local_queue;
  local_queue.swap(callback_queue_);

  while (local_queue.size() > 0) {
    std::move(local_queue.front()).Run(device_owned, profile_owned);
    local_queue.pop();
  }
}

// JNI_EnterpriseInfo_UpdateNativeOwnedState() is static function, this makes
// friending it a hassle because it must be declared in the file that the friend
// declaration is in, but its declaration can't be included in multiple places
// or things get messy and the linker gets mad. This helper class exists only to
// friend the JNI function and is, in turn, friended by AndroidEnterpriseInfo
// which allows for the private ServiceCallbacks() to be reached.
class AndroidEnterpriseInfoFriendHelper {
 private:
  friend void ::JNI_EnterpriseInfo_UpdateNativeOwnedState(
      JNIEnv* env,
      bool hasDeviceOwnerApp,
      bool hasProfileOwnerApp);

  static void ForwardToServiceCallbacks(bool device_owned, bool profile_owned) {
    AndroidEnterpriseInfo::GetInstance()->ServiceCallbacks(device_owned,
                                                           profile_owned);
  }
};

}  // namespace policy

static void JNI_EnterpriseInfo_UpdateNativeOwnedState(JNIEnv* env,
                                                      bool hasDeviceOwnerApp,
                                                      bool hasProfileOwnerApp) {
  policy::AndroidEnterpriseInfoFriendHelper::ForwardToServiceCallbacks(
      hasDeviceOwnerApp, hasProfileOwnerApp);
}

DEFINE_JNI(EnterpriseInfo)
