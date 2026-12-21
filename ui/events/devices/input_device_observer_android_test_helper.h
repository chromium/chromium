// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_EVENTS_DEVICES_INPUT_DEVICE_OBSERVER_ANDROID_TEST_HELPER_H_
#define UI_EVENTS_DEVICES_INPUT_DEVICE_OBSERVER_ANDROID_TEST_HELPER_H_

#include <jni.h>

#include <string>

#include "third_party/jni_zero/jni_zero.h"
#include "ui/events/devices/events_devices_export.h"
#include "ui/events/devices/input_device.h"
#include "ui/events/devices/keyboard_device.h"
#include "ui/events/devices/touchpad_device.h"
#include "ui/events/devices/touchscreen_device.h"
#include "ui/events/devices/ui_events_devices_jni_headers/InputDeviceObserver_shared_jni.h"

namespace ui {

EVENTS_DEVICES_EXPORT KeyboardDevice KeyboardDeviceFromJavaForTesting(
    JNIEnv* env,
    jni_zero::JavaRef<JInputDeviceObserver_InputDeviceData> j_device);

EVENTS_DEVICES_EXPORT InputDevice MouseDeviceFromJavaForTesting(
    JNIEnv* env,
    jni_zero::JavaRef<JInputDeviceObserver_InputDeviceData> j_device);

EVENTS_DEVICES_EXPORT TouchpadDevice TouchpadDeviceFromJavaForTesting(
    JNIEnv* env,
    jni_zero::JavaRef<JInputDeviceObserver_InputDeviceData> j_device);

EVENTS_DEVICES_EXPORT TouchscreenDevice TouchscreenDeviceFromJavaForTesting(
    JNIEnv* env,
    jni_zero::JavaRef<JInputDeviceObserver_InputDeviceData> j_device);

EVENTS_DEVICES_EXPORT
jni_zero::ScopedJavaLocalRef<JInputDeviceObserver_InputDeviceData>
CreateInputDeviceDataForTesting(JNIEnv* env,
                                int id,
                                const std::string& name,
                                bool is_external,
                                bool is_virtual,
                                int vendor_id,
                                int product_id);

}  // namespace ui

#endif  // UI_EVENTS_DEVICES_INPUT_DEVICE_OBSERVER_ANDROID_TEST_HELPER_H_
