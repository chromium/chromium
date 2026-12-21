// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_DEVICE_POSTURE_DEVICE_POSTURE_PLATFORM_PROVIDER_ANDROID_H_
#define CONTENT_BROWSER_DEVICE_POSTURE_DEVICE_POSTURE_PLATFORM_PROVIDER_ANDROID_H_

#include <jni.h>

#include "content/browser/device_posture/device_posture_platform_provider.h"
#include "content/public/android/content_jni_headers/DevicePosturePlatformProviderAndroid_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {

class DevicePosturePlatformProviderAndroid
    : public DevicePosturePlatformProvider {
 public:
  explicit DevicePosturePlatformProviderAndroid(WebContents* web_contents);
  ~DevicePosturePlatformProviderAndroid() override;

  DevicePosturePlatformProviderAndroid(
      const DevicePosturePlatformProviderAndroid&) = delete;
  DevicePosturePlatformProviderAndroid& operator=(
      const DevicePosturePlatformProviderAndroid&) = delete;

  void StartListening() override;
  void StopListening() override;

  void UpdateDisplayFeature(JNIEnv* env,
                            bool device_posture,
                            int display_feature_bounds_left,
                            int display_feature_bounds_top,
                            int display_feature_bounds_right,
                            int display_feature_bounds_bottom);

 private:
  void NotifyDisplayFeatureChangeIfNeeded(
      const gfx::Rect& display_feature_bounds);
  void NotifyDevicePostureChangeIfNeeded(bool is_folded);

  jni_zero::ScopedJavaGlobalRef<JDevicePosturePlatformProviderAndroid>
      java_device_posture_provider_;
};

}  // namespace content

#endif  // CONTENT_BROWSER_DEVICE_POSTURE_DEVICE_POSTURE_PLATFORM_PROVIDER_ANDROID_H_
