// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/screen_orientation/screen_orientation_delegate_android.h"

#include "content/browser/screen_orientation/screen_orientation_provider.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/device_form_factor.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "content/public/android/content_jni_headers/ScreenOrientationProviderImpl_jni.h"

namespace content {

ScreenOrientationDelegateAndroid::ScreenOrientationDelegateAndroid() {
  ScreenOrientationProvider::SetDelegate(this);
}

ScreenOrientationDelegateAndroid::~ScreenOrientationDelegateAndroid() {
  ScreenOrientationProvider::SetDelegate(nullptr);
}

bool ScreenOrientationDelegateAndroid::FullScreenRequired(
    WebContents* web_contents) {
  return true;
}

bool ScreenOrientationDelegateAndroid::Lock(
    WebContents* web_contents,
    device::mojom::ScreenOrientationLockType lock_orientation) {
  jni_zero::ScopedJavaLocalRef<JScreenOrientationProviderImpl> java_instance =
      Java_ScreenOrientationProviderImpl_getInstance(
          jni_zero::AttachCurrentThread());
  Java_ScreenOrientationProviderImpl_lockOrientationForWebContents(
      jni_zero::AttachCurrentThread(), java_instance,
      static_cast<WebContentsImpl*>(web_contents)->GetJavaWebContents(),
      static_cast<int8_t>(lock_orientation));
  return true;
}

bool ScreenOrientationDelegateAndroid::IsPhone() const {
  return ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE;
}

bool ScreenOrientationDelegateAndroid::ScreenOrientationProviderSupported(
    WebContents* web_contentss) {
  // Since orientation lock behavior is unpredictable on non-phone form factors,
  // don't claim to support it.
  if (base::FeatureList::IsEnabled(
          features::kRestrictOrientationLockToPhones) &&
      !IsPhone()) {
    return false;
  }

  // TODO(MLamouri): Consider moving isOrientationLockEnabled to a separate
  // function, so reported error messages can differentiate between the device
  // never supporting orientation or currently not support orientation.
  jni_zero::ScopedJavaLocalRef<JScreenOrientationProviderImpl> java_instance =
      Java_ScreenOrientationProviderImpl_getInstance(
          jni_zero::AttachCurrentThread());
  return Java_ScreenOrientationProviderImpl_isOrientationLockEnabled(
      jni_zero::AttachCurrentThread(), java_instance);
}

void ScreenOrientationDelegateAndroid::Unlock(WebContents* web_contents) {
  jni_zero::ScopedJavaLocalRef<JScreenOrientationProviderImpl> java_instance =
      Java_ScreenOrientationProviderImpl_getInstance(
          jni_zero::AttachCurrentThread());
  Java_ScreenOrientationProviderImpl_unlockOrientationForWebContents(
      jni_zero::AttachCurrentThread(), java_instance,
      static_cast<WebContentsImpl*>(web_contents)->GetJavaWebContents());
}

} // namespace content

DEFINE_JNI(ScreenOrientationProviderImpl)
