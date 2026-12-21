// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_DEVICE_USB_USB_INTERFACE_ANDROID_H_
#define SERVICES_DEVICE_USB_USB_INTERFACE_ANDROID_H_

#include "services/device/usb/jni_headers/ChromeUsbInterface_shared_jni.h"
#include "services/device/usb/usb_descriptors.h"
#include "third_party/jni_zero/jni_zero.h"

namespace device {

class UsbInterfaceAndroid {
 public:
  static mojom::UsbInterfaceInfoPtr Convert(
      JNIEnv* env,
      jni_zero::JavaRef<JUsbInterface> usb_interface);
};

}  // namespace device

#endif  // SERVICES_DEVICE_USB_USB_INTERFACE_ANDROID_H_
