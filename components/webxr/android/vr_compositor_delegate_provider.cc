// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webxr/android/vr_compositor_delegate_provider.h"

namespace webxr {

VrCompositorDelegateProvider::VrCompositorDelegateProvider(
    jni_zero::JavaRef<JVrCompositorDelegateProvider>
        j_compositor_delegate_provider)
    : j_compositor_delegate_provider_(j_compositor_delegate_provider) {}

VrCompositorDelegateProvider::~VrCompositorDelegateProvider() = default;

VrCompositorDelegateProvider::VrCompositorDelegateProvider(
    const VrCompositorDelegateProvider& other) = default;
VrCompositorDelegateProvider& VrCompositorDelegateProvider::operator=(
    const VrCompositorDelegateProvider& other) = default;

jni_zero::ScopedJavaLocalRef<jobject>
VrCompositorDelegateProvider::GetJavaObject() const {
  return jni_zero::ScopedJavaLocalRef<jobject>(j_compositor_delegate_provider_);
}

}  // namespace webxr
