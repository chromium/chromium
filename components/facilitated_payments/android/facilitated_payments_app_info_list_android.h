// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_FACILITATED_PAYMENTS_ANDROID_FACILITATED_PAYMENTS_APP_INFO_LIST_ANDROID_H_
#define COMPONENTS_FACILITATED_PAYMENTS_ANDROID_FACILITATED_PAYMENTS_APP_INFO_LIST_ANDROID_H_

#include <cstddef>

#include "components/facilitated_payments/android/java/jni_headers/DeviceDelegate_shared_jni.h"
#include "components/facilitated_payments/core/browser/facilitated_payments_app_info_list.h"
#include "third_party/jni_zero/jni_zero.h"

namespace payments::facilitated {

class FacilitatedPaymentsAppInfoListAndroid
    : public FacilitatedPaymentsAppInfoList {
 public:
  explicit FacilitatedPaymentsAppInfoListAndroid(
      jni_zero::ScopedJavaLocalRef<JArray<JResolveInfo>> apps);
  ~FacilitatedPaymentsAppInfoListAndroid() override;

  // FacilitatedPaymentsAppInfoList:
  size_t Size() const override;

  const jni_zero::ScopedJavaLocalRef<JArray<JResolveInfo>>& GetJavaArray()
      const;

 private:
  jni_zero::ScopedJavaLocalRef<JArray<JResolveInfo>> apps_;
};

}  // namespace payments::facilitated

#endif  // COMPONENTS_FACILITATED_PAYMENTS_ANDROID_FACILITATED_PAYMENTS_APP_INFO_LIST_ANDROID_H_
