// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/device/usb/usb_configuration_android.h"

#include "services/device/usb/usb_interface_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "services/device/usb/jni_headers/ChromeUsbConfiguration_jni.h"

using jni_zero::ScopedJavaLocalRef;

namespace device {

// static
mojom::UsbConfigurationInfoPtr UsbConfigurationAndroid::Convert(
    JNIEnv* env,
    jni_zero::JavaRef<JUsbConfiguration> usb_configuration) {
  ScopedJavaLocalRef<JChromeUsbConfiguration> wrapper =
      Java_ChromeUsbConfiguration_create(env, usb_configuration);

  mojom::UsbConfigurationInfoPtr config = BuildUsbConfigurationInfoPtr(
      Java_ChromeUsbConfiguration_getConfigurationValue(env, wrapper),
      Java_ChromeUsbConfiguration_isSelfPowered(env, wrapper),
      Java_ChromeUsbConfiguration_isRemoteWakeup(env, wrapper),
      Java_ChromeUsbConfiguration_getMaxPower(env, wrapper));

  // Java_ChromeUsbConfiguration_getInterfaces() returns UsbInterface[] as
  // jobjectArray, which does not implicitly convert to JArray<JUsbInterface>.
  ScopedJavaLocalRef<JArray<JUsbInterface>> interfaces_array =
      Java_ChromeUsbConfiguration_getInterfaces(env, wrapper)
          .As<JArray<JUsbInterface>>();
  jni_zero::JArrayView<JUsbInterface> interfaces =
      interfaces_array.CreateView(env);
  config->interfaces.reserve(interfaces.size());
  for (auto interface : interfaces) {
    config->interfaces.push_back(UsbInterfaceAndroid::Convert(env, interface));
  }
  AggregateInterfacesForConfig(config.get());

  return config;
}

}  // namespace device

DEFINE_JNI(ChromeUsbConfiguration)
