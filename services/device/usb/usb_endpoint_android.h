// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_DEVICE_USB_USB_ENDPOINT_ANDROID_H_
#define SERVICES_DEVICE_USB_USB_ENDPOINT_ANDROID_H_

#include "services/device/public/mojom/usb_device.mojom.h"
#include "services/device/usb/jni_headers/ChromeUsbEndpoint_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace device {

class UsbEndpointAndroid {
 public:
  static mojom::UsbEndpointInfoPtr Convert(
      JNIEnv* env,
      jni_zero::JavaRef<JUsbEndpoint> usb_endpoint);
};

}  // namespace device

#endif  // SERVICES_DEVICE_USB_USB_ENDPOINT_ANDROID_H_
