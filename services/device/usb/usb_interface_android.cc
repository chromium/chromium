// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/device/usb/usb_interface_android.h"

#include "services/device/usb/usb_endpoint_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "services/device/usb/jni_headers/ChromeUsbInterface_jni.h"

using jni_zero::ScopedJavaLocalRef;

namespace device {

// static
mojom::UsbInterfaceInfoPtr UsbInterfaceAndroid::Convert(
    JNIEnv* env,
    jni_zero::JavaRef<JUsbInterface> usb_interface) {
  ScopedJavaLocalRef<JChromeUsbInterface> wrapper =
      ChromeUsbInterfaceJni::create(env, usb_interface);

  uint8_t alternate_setting = wrapper->getAlternateSetting(env);

  auto interface = BuildUsbInterfaceInfoPtr(
      wrapper->getInterfaceNumber(env), alternate_setting,
      wrapper->getInterfaceClass(env), wrapper->getInterfaceSubclass(env),
      wrapper->getInterfaceProtocol(env));

  ScopedJavaLocalRef<JArray<JUsbEndpoint>> endpoints_array =
      wrapper->getEndpoints(env);
  jni_zero::JArrayView<JUsbEndpoint> endpoints =
      endpoints_array.CreateView(env);
  interface->alternates[0]->endpoints.reserve(endpoints.size());
  for (auto endpoint : endpoints) {
    interface->alternates[0]->endpoints.push_back(
        UsbEndpointAndroid::Convert(env, endpoint));
  }

  return interface;
}

}  // namespace device

DEFINE_JNI(ChromeUsbInterface)
