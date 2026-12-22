// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/device/usb/usb_endpoint_android.h"

#include "services/device/usb/usb_descriptors.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "services/device/usb/jni_headers/ChromeUsbEndpoint_jni.h"

namespace device {

// static
mojom::UsbEndpointInfoPtr UsbEndpointAndroid::Convert(
    JNIEnv* env,
    jni_zero::JavaRef<JUsbEndpoint> usb_endpoint) {
  jni_zero::ScopedJavaLocalRef<JChromeUsbEndpoint> wrapper =
      ChromeUsbEndpointJni::create(env, usb_endpoint);

  return BuildUsbEndpointInfoPtr(
      wrapper->getAddress(env), wrapper->getAttributes(env),
      wrapper->getMaxPacketSize(env), wrapper->getInterval(env));
}

}  // namespace device

DEFINE_JNI(ChromeUsbEndpoint)
