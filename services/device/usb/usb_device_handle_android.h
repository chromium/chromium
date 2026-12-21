// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_DEVICE_USB_USB_DEVICE_HANDLE_ANDROID_H_
#define SERVICES_DEVICE_USB_USB_DEVICE_HANDLE_ANDROID_H_

#include "base/memory/scoped_refptr.h"
#include "services/device/usb/jni_headers/ChromeUsbConnection_shared_jni.h"
#include "services/device/usb/usb_device_handle_usbfs.h"
#include "third_party/jni_zero/jni_zero.h"

namespace device {

class UsbDevice;

// Extends UsbDeviceHandleUsbfs with support for managing a device connection
// through an instance of android.hardware.usb.UsbDeviceConnection.
class UsbDeviceHandleAndroid : public UsbDeviceHandleUsbfs {
 public:
  static scoped_refptr<UsbDeviceHandleAndroid> Create(
      JNIEnv* env,
      scoped_refptr<UsbDevice> device,
      jni_zero::JavaRef<JUsbDeviceConnection> usb_connection);

 private:
  // |wrapper| is an instance of org.chromium.device.usb.ChromeUsbConnection.
  UsbDeviceHandleAndroid(scoped_refptr<UsbDevice> device,
                         base::ScopedFD fd,
                         jni_zero::JavaRef<JChromeUsbConnection> wrapper);
  ~UsbDeviceHandleAndroid() override;

  // UsbDeviceHandleUsbfs:
  void FinishClose() override;

  void CloseConnection();

  // Java object org.chromium.device.usb.ChromeUsbConnection.
  jni_zero::ScopedJavaGlobalRef<JChromeUsbConnection> j_object_;
};

}  // namespace device

#endif  // SERVICES_DEVICE_USB_USB_DEVICE_HANDLE_ANDROID_H_
