// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_WEBXR_ANDROID_AR_COMPOSITOR_DELEGATE_PROVIDER_H_
#define COMPONENTS_WEBXR_ANDROID_AR_COMPOSITOR_DELEGATE_PROVIDER_H_

#include "components/webxr/android/xr_jni_headers/XrSessionCoordinator_shared_jni.h"
#include "device/vr/android/compositor_delegate_provider.h"
#include "third_party/jni_zero/jni_zero.h"

namespace webxr {

// Wrapper around Java object that implements ArCompositorDelegateProvider
// interface (see ArCompositorDelegateProvider.java).
class ArCompositorDelegateProvider : public device::CompositorDelegateProvider {
 public:
  explicit ArCompositorDelegateProvider(
      jni_zero::JavaRef<JArCompositorDelegateProvider>
          j_compositor_delegate_provider);
  ~ArCompositorDelegateProvider() override;

  ArCompositorDelegateProvider(const ArCompositorDelegateProvider& other);
  ArCompositorDelegateProvider& operator=(
      const ArCompositorDelegateProvider& other);

  jni_zero::ScopedJavaLocalRef<jobject> GetJavaObject() const override;

 private:
  jni_zero::ScopedJavaGlobalRef<JArCompositorDelegateProvider>
      j_compositor_delegate_provider_;
};

}  // namespace webxr

#endif  // COMPONENTS_WEBXR_ANDROID_AR_COMPOSITOR_DELEGATE_PROVIDER_H_
