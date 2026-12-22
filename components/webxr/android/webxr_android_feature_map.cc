// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/vr/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_VR)
#include "device/vr/public/cpp/features.h"
#endif

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/webxr/android/features_jni/WebXrAndroidFeatureMap_jni.h"

namespace webxr {
static bool JNI_WebXrAndroidFeatureMap_IsOpenXrEnabled() {
#if BUILDFLAG(ENABLE_OPENXR)
  return device::features::IsOpenXrEnabled();
#else
  return false;
#endif
}

static bool JNI_WebXrAndroidFeatureMap_IsHandTrackingEnabled() {
#if BUILDFLAG(ENABLE_OPENXR)
  return device::features::IsHandTrackingEnabled();
#else
  return false;
#endif
}

static bool JNI_WebXrAndroidFeatureMap_IsOpenXrAndroidSystemKeyboardEnabled() {
#if BUILDFLAG(ENABLE_OPENXR)
  return base::FeatureList::IsEnabled(
      device::features::kOpenXrAndroidSystemKeyboard);
#else
  return false;
#endif
}

}  // namespace webxr

DEFINE_JNI(WebXrAndroidFeatureMap)
