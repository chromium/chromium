// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/events/devices/input_device_observer_android.h"

#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/memory/singleton.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/threading/thread_restrictions.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/events/devices/device_data_manager.h"
#include "ui/events/devices/input_device_observer_android_test_helper.h"
#include "ui/events/devices/keyboard_device.h"
#include "ui/events/devices/touchpad_device.h"
#include "ui/events/devices/touchscreen_device.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "ui/events/devices/ui_events_devices_jni_headers/InputDeviceObserver_jni.h"

using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace ui {

struct InputDeviceObserverAndroid::InputDeviceLists {
  InputDeviceLists() = default;
  InputDeviceLists(InputDeviceLists&&) = default;
  InputDeviceLists& operator=(InputDeviceLists&&) = default;
  ~InputDeviceLists() = default;

  std::vector<KeyboardDevice> keyboards;
  std::vector<InputDevice> mice;
  std::vector<TouchpadDevice> touchpads;
  std::vector<TouchscreenDevice> touchscreens;
};

namespace {

InputDeviceType GetInputDeviceType(bool is_virtual, bool is_external) {
  if (is_virtual) {
    return INPUT_DEVICE_UNKNOWN;
  }
  // Android's InputDevice does not distinguish between USB and Bluetooth
  // external devices, so we conservatively map all external devices to USB.
  return is_external ? INPUT_DEVICE_USB : INPUT_DEVICE_INTERNAL;
}

KeyboardDevice KeyboardDeviceFromJava(
    JNIEnv* env,
    JavaRef<JInputDeviceObserver_InputDeviceData> j_device) {
  int id = j_device->getId(env);
  std::string name = j_device->getName(env);
  bool is_external = j_device->isExternal(env);
  bool is_virtual = j_device->isVirtual(env);

  KeyboardDevice keyboard(id, GetInputDeviceType(is_virtual, is_external),
                          name);
  keyboard.vendor_id = j_device->getVendorId(env);
  keyboard.product_id = j_device->getProductId(env);
  return keyboard;
}

InputDevice MouseDeviceFromJava(
    JNIEnv* env,
    JavaRef<JInputDeviceObserver_InputDeviceData> j_device) {
  int id = j_device->getId(env);
  std::string name = j_device->getName(env);
  bool is_external = j_device->isExternal(env);
  bool is_virtual = j_device->isVirtual(env);

  InputDevice mouse(id + InputDeviceObserverAndroid::kMouseIdOffset,
                    GetInputDeviceType(is_virtual, is_external), name);
  mouse.vendor_id = j_device->getVendorId(env);
  mouse.product_id = j_device->getProductId(env);
  return mouse;
}

TouchpadDevice TouchpadDeviceFromJava(
    JNIEnv* env,
    JavaRef<JInputDeviceObserver_InputDeviceData> j_device) {
  int id = j_device->getId(env);
  std::string name = j_device->getName(env);
  bool is_external = j_device->isExternal(env);
  bool is_virtual = j_device->isVirtual(env);

  TouchpadDevice touchpad(id + InputDeviceObserverAndroid::kTouchpadIdOffset,
                          GetInputDeviceType(is_virtual, is_external), name);
  touchpad.vendor_id = j_device->getVendorId(env);
  touchpad.product_id = j_device->getProductId(env);
  return touchpad;
}

TouchscreenDevice TouchscreenDeviceFromJava(
    JNIEnv* env,
    JavaRef<JInputDeviceObserver_InputDeviceData> j_device) {
  int id = j_device->getId(env);
  std::string name = j_device->getName(env);
  bool is_external = j_device->isExternal(env);
  bool is_virtual = j_device->isVirtual(env);

  TouchscreenDevice touchscreen(
      id + InputDeviceObserverAndroid::kTouchscreenIdOffset,
      GetInputDeviceType(is_virtual, is_external), name, gfx::Size(),
      /*touch_points=*/0);
  touchscreen.vendor_id = j_device->getVendorId(env);
  touchscreen.product_id = j_device->getProductId(env);
  return touchscreen;
}

}  // namespace

// static
InputDeviceObserverAndroid::InputDeviceLists
InputDeviceObserverAndroid::FetchInputDeviceLists() {
  base::AssertLongCPUWorkAllowed();
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  InputDeviceLists lists;
  JNIEnv* env = jni_zero::AttachCurrentThread();
  std::vector<ScopedJavaLocalRef<JInputDeviceObserver_InputDeviceData>>
      j_devices = InputDeviceObserverJni::getInputDevices(env);
  for (const auto& j_device : j_devices) {
    if (j_device->isKeyboard(env)) {
      lists.keyboards.push_back(KeyboardDeviceFromJava(env, j_device));
    }
    if (j_device->isMouse(env)) {
      lists.mice.push_back(MouseDeviceFromJava(env, j_device));
    }
    if (j_device->isTouchpad(env)) {
      lists.touchpads.push_back(TouchpadDeviceFromJava(env, j_device));
    }
    if (j_device->isTouchscreen(env)) {
      lists.touchscreens.push_back(TouchscreenDeviceFromJava(env, j_device));
    }
  }
  return lists;
}

InputDeviceObserverAndroid::InputDeviceObserverAndroid() {
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

InputDeviceObserverAndroid::~InputDeviceObserverAndroid() = default;

void InputDeviceObserverAndroid::Initialize() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DeviceDataManager::CreateInstance();
  ScheduleUpdateInputDevices(/*notify_observers=*/false);
}

void InputDeviceObserverAndroid::Shutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  weak_ptr_factory_.InvalidateWeakPtrs();
  update_in_flight_ = false;
  update_pending_ = false;
  notify_observers_ = false;
  DeviceDataManager::DeleteInstance();
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

InputDeviceObserverAndroid* InputDeviceObserverAndroid::GetInstance() {
  return base::Singleton<
      InputDeviceObserverAndroid,
      base::LeakySingletonTraits<InputDeviceObserverAndroid>>::get();
}

void InputDeviceObserverAndroid::AddObserver(
    ui::InputDeviceEventObserver* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.AddObserver(observer);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  InputDeviceObserverJni::addObserver(env);
}

void InputDeviceObserverAndroid::RemoveObserver(
    ui::InputDeviceEventObserver* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.RemoveObserver(observer);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  InputDeviceObserverJni::removeObserver(env);
}

static void JNI_InputDeviceObserver_InputConfigurationChanged() {
  InputDeviceObserverAndroid::GetInstance()
      ->UpdateAndNotifyDeviceConfigurationChanged();
}

void InputDeviceObserverAndroid::UpdateAndNotifyDeviceConfigurationChanged() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ScheduleUpdateInputDevices(/*notify_observers=*/true);
}

void InputDeviceObserverAndroid::ScheduleUpdateInputDevices(
    bool notify_observers) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(base::ThreadPoolInstance::Get());
  CHECK(base::SequencedTaskRunner::HasCurrentDefault());
  notify_observers_ |= notify_observers;
  if (update_in_flight_) {
    update_pending_ = true;
    return;
  }
  update_in_flight_ = true;
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&InputDeviceObserverAndroid::FetchInputDeviceLists),
      base::BindOnce(&InputDeviceObserverAndroid::OnInputDevicesFetched,
                     weak_ptr_factory_.GetWeakPtr()));
}

void InputDeviceObserverAndroid::OnInputDevicesFetched(InputDeviceLists lists) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  update_in_flight_ = false;
  if (!DeviceDataManager::HasInstance()) {
    update_pending_ = false;
    notify_observers_ = false;
    return;
  }
  const bool update_pending = std::exchange(update_pending_, false);
  const bool notify_observers =
      !update_pending && std::exchange(notify_observers_, false);
  ApplyInputDeviceLists(std::move(lists), notify_observers);
  if (update_pending) {
    ScheduleUpdateInputDevices(/*notify_observers=*/true);
  }
}

void InputDeviceObserverAndroid::ApplyInputDeviceLists(InputDeviceLists lists,
                                                       bool notify_observers) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!DeviceDataManager::HasInstance()) {
    return;
  }
  DeviceDataManager* device_data_manager = DeviceDataManager::GetInstance();
  DeviceHotplugEventObserver* observer = device_data_manager;

  observer->OnKeyboardDevicesUpdated(lists.keyboards);
  observer->OnMouseDevicesUpdated(lists.mice);
  observer->OnTouchpadDevicesUpdated(lists.touchpads);
  observer->OnTouchscreenDevicesUpdated(lists.touchscreens);

  if (!device_data_manager->AreDeviceListsComplete()) {
    observer->OnDeviceListsComplete();
  }

  if (notify_observers) {
    // TODO(crbug.com/520432048): Refactor to only notify for the specific type
    // of input device that changed instead of notifying for all types.
    observers_.Notify(
        &ui::InputDeviceEventObserver::OnInputDeviceConfigurationChanged,
        InputDeviceEventObserver::kMouse | InputDeviceEventObserver::kKeyboard |
            InputDeviceEventObserver::kTouchpad |
            InputDeviceEventObserver::kTouchscreen);
  }
}

// Test helper implementations (declared in
// input_device_observer_android_test_helper.h)
KeyboardDevice KeyboardDeviceFromJavaForTesting(
    JNIEnv* env,
    JavaRef<JInputDeviceObserver_InputDeviceData> j_device) {
  return KeyboardDeviceFromJava(env, j_device);
}

InputDevice MouseDeviceFromJavaForTesting(
    JNIEnv* env,
    JavaRef<JInputDeviceObserver_InputDeviceData> j_device) {
  return MouseDeviceFromJava(env, j_device);
}

TouchpadDevice TouchpadDeviceFromJavaForTesting(
    JNIEnv* env,
    JavaRef<JInputDeviceObserver_InputDeviceData> j_device) {
  return TouchpadDeviceFromJava(env, j_device);
}

TouchscreenDevice TouchscreenDeviceFromJavaForTesting(
    JNIEnv* env,
    JavaRef<JInputDeviceObserver_InputDeviceData> j_device) {
  return TouchscreenDeviceFromJava(env, j_device);
}

ScopedJavaLocalRef<JInputDeviceObserver_InputDeviceData>
CreateInputDeviceDataForTesting(JNIEnv* env,
                                int id,
                                const std::string& name,
                                bool is_external,
                                bool is_virtual,
                                int vendor_id,
                                int product_id) {
  return InputDeviceObserver_InputDeviceDataJni::New(
      env, id, name, is_external, is_virtual, vendor_id, product_id,
      /*isKeyboard=*/false, /*isMouse=*/false, /*isTouchpad=*/false,
      /*isTouchscreen=*/false);
}

}  // namespace ui

DEFINE_JNI(InputDeviceObserver)
