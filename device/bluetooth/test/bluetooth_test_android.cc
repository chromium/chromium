// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/bluetooth/test/bluetooth_test_android.h"

#include <algorithm>
#include <iterator>
#include <sstream>

#include "base/android/callback_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "device/bluetooth/android/wrappers.h"
#include "device/bluetooth/bluetooth_adapter_android.h"
#include "device/bluetooth/bluetooth_common.h"
#include "device/bluetooth/bluetooth_device.h"
#include "device/bluetooth/bluetooth_device_android.h"
#include "device/bluetooth/bluetooth_remote_gatt_characteristic_android.h"
#include "device/bluetooth/bluetooth_remote_gatt_descriptor_android.h"
#include "device/bluetooth/bluetooth_remote_gatt_service_android.h"
#include "device/bluetooth/bluetooth_socket_android.h"
#include "device/bluetooth/test/bluetooth_test.h"
#include "device/bluetooth/test/test_bluetooth_adapter_observer.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "device/bluetooth_test_jni_headers/Fakes_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace device {

BluetoothTestAndroid::BluetoothTestAndroid() = default;

BluetoothTestAndroid::BluetoothTestAndroid(
    base::test::TaskEnvironment::TimeSource time_source)
    : BluetoothTestBase(time_source) {}

BluetoothTestAndroid::~BluetoothTestAndroid() {
}

void BluetoothTestAndroid::SetUp() {
  // Set the permission to true so that we can use the API.
  FakesJni::setLocationServicesState(AttachCurrentThread(),
                                     true /* isEnabled */);
  FakesJni::initFakeThreadUtilsWrapper(AttachCurrentThread(),
                                       reinterpret_cast<intptr_t>(this));
}

void BluetoothTestAndroid::TearDown() {
  // Unit tests are able to reset the adapter themselves (e.g.
  // BluetoothTest::TogglePowerFakeAdapter_DestroyWithPending), so this check is
  // necessary.
  if (adapter_) {
    BluetoothAdapter::DeviceList devices = adapter_->GetDevices();
    for (auto* device : devices) {
      DeleteDevice(device);
    }
  }
  EXPECT_EQ(0, gatt_open_connections_);

  BluetoothTestBase::TearDown();
}

void BluetoothTestAndroid::PostTaskFromJava(base::OnceClosure&& runnable) {
  task_environment_.GetMainThreadTaskRunner()->PostTask(FROM_HERE,
                                                        std::move(runnable));
}

void BluetoothTestAndroid::PostDelayedTaskFromJava(base::OnceClosure&& runnable,
                                                   int64_t delayMillis) {
  task_environment_.GetMainThreadTaskRunner()->PostDelayedTask(
      FROM_HERE, std::move(runnable), base::Milliseconds(delayMillis));
}

void BluetoothTestAndroid::InitWithDefaultAdapter() {
  j_default_bluetooth_adapter_ =
      BluetoothAdapterWrapper_CreateWithDefaultAdapter();
  adapter_ = BluetoothAdapterAndroid::Create(j_default_bluetooth_adapter_);
}

void BluetoothTestAndroid::InitWithoutDefaultAdapter() {
  adapter_ = BluetoothAdapterAndroid::Create(nullptr);
}

void BluetoothTestAndroid::InitWithFakeAdapter() {
  j_fake_bluetooth_adapter_.Reset(Fakes_FakeBluetoothAdapterJni::create(
      AttachCurrentThread(), reinterpret_cast<intptr_t>(this)));

  // FakeBluetoothAdapter extends BluetoothAdapterWrapper in Java, but JNI
  // mirror types do not encode Java inheritance.
  adapter_ = BluetoothAdapterAndroid::Create(
      j_fake_bluetooth_adapter_.As<JBluetoothAdapterWrapper>());
}

bool BluetoothTestAndroid::DenyPermission() {
  j_fake_bluetooth_adapter_->setFakePermission(AttachCurrentThread(), false);
  return true;
}

BluetoothDevice* BluetoothTestAndroid::SimulateLowEnergyDevice(
    int device_ordinal) {
  TestBluetoothAdapterObserver observer(adapter_);
  j_fake_bluetooth_adapter_->simulateLowEnergyDevice(AttachCurrentThread(),
                                                     device_ordinal);
  return observer.last_device();
}

BluetoothDevice* BluetoothTestAndroid::SimulateClassicDevice() {
  std::string address = SimulatePairedClassicDevice(0);
  return adapter_->GetDevice(address);
}

std::string BluetoothTestAndroid::SimulatePairedClassicDevice(
    int device_ordinal,
    bool notify_callback) {
  std::string address = j_fake_bluetooth_adapter_->simulatePairedClassicDevice(
      AttachCurrentThread(), device_ordinal, notify_callback);
  // BluetoothAdapterAndroid only pulls bonded devices from the system when
  // GetDevices() is called.
  adapter_->GetDevices();
  return address;
}

void BluetoothTestAndroid::UnpairDevice(std::string address) {
  j_fake_bluetooth_adapter_->unpairDevice(AttachCurrentThread(), address);
}

void BluetoothTestAndroid::SimulateAclConnectStateChange(
    BluetoothDevice* device,
    uint8_t transport,
    bool connected) {
  BluetoothDeviceAndroid* device_android =
      static_cast<BluetoothDeviceAndroid*>(device);
  Fakes_FakeBluetoothDeviceJni::aclConnectionStateChange(
      AttachCurrentThread(), device_android->GetJavaObject(), transport,
      connected);
}

void BluetoothTestAndroid::RememberDeviceForSubsequentAction(
    BluetoothDevice* device) {
  BluetoothDeviceAndroid* device_android =
      static_cast<BluetoothDeviceAndroid*>(device);

  Fakes_FakeBluetoothDeviceJni::rememberDeviceForSubsequentAction(
      AttachCurrentThread(), device_android->GetJavaObject());
}

void BluetoothTestAndroid::SetEnabledDeviceTransport(
    BluetoothTransport transport) {
  j_fake_bluetooth_adapter_->setEnabledTransport(AttachCurrentThread(),
                                                 transport);
}

void BluetoothTestAndroid::SimulateLocationServicesOff() {
  FakesJni::setLocationServicesState(AttachCurrentThread(),
                                     false /* isEnabled */);
}

void BluetoothTestAndroid::ForceIllegalStateException() {
  j_fake_bluetooth_adapter_->forceIllegalStateException(AttachCurrentThread());
}

void BluetoothTestAndroid::FailCurrentLeScan(int error_code) {
  j_fake_bluetooth_adapter_->failCurrentLeScan(AttachCurrentThread(),
                                               error_code);
}

void BluetoothTestAndroid::SimulateGattConnection(BluetoothDevice* device) {
  BluetoothDeviceAndroid* device_android =
      static_cast<BluetoothDeviceAndroid*>(device);

  Fakes_FakeBluetoothDeviceJni::connectionStateChange(
      AttachCurrentThread(), device_android->GetJavaObject(),
      0,      // android.bluetooth.BluetoothGatt.GATT_SUCCESS
      true);  // connected
}

void BluetoothTestAndroid::FailNextGattConnection(BluetoothDevice* device) {
  auto* device_android = static_cast<BluetoothDeviceAndroid*>(device);
  Fakes_FakeBluetoothDeviceJni::failNextGattConnection(
      AttachCurrentThread(), device_android->GetJavaObject());
}

void BluetoothTestAndroid::SimulateGattConnectionError(
    BluetoothDevice* device,
    BluetoothDevice::ConnectErrorCode) {
  BluetoothDeviceAndroid* device_android =
      static_cast<BluetoothDeviceAndroid*>(device);

  Fakes_FakeBluetoothDeviceJni::connectionStateChange(
      AttachCurrentThread(), device_android->GetJavaObject(),
      // TODO(ortuno): Add all types of errors Android can produce. For now we
      // just return a timeout error.
      // http://crbug.com/578191
      0x08,    // Connection Timeout from Bluetooth Spec.
      false);  // connected
}

void BluetoothTestAndroid::SimulateGattDisconnection(BluetoothDevice* device) {
  BluetoothDeviceAndroid* device_android =
      static_cast<BluetoothDeviceAndroid*>(device);

  Fakes_FakeBluetoothDeviceJni::connectionStateChange(
      AttachCurrentThread(), device_android->GetJavaObject(),
      0x13,    // Connection terminate by peer user from Bluetooth Spec.
      false);  // disconnected
}

void BluetoothTestAndroid::SimulateGattServicesDiscovered(
    BluetoothDevice* device,
    const std::vector<std::string>& uuids,
    const std::vector<std::string>& blocked_uuids) {
  DCHECK(blocked_uuids.empty()) << "Setting blocked_uuids unsupported.";
  BluetoothDeviceAndroid* device_android = nullptr;
  if (device) {
    device_android = static_cast<BluetoothDeviceAndroid*>(device);
  }

  // Join UUID strings into a single string.
  std::ostringstream uuids_space_delimited;
  std::ranges::copy(
      uuids, std::ostream_iterator<std::string>(uuids_space_delimited, " "));

  JNIEnv* env = AttachCurrentThread();
  Fakes_FakeBluetoothDeviceJni::servicesDiscovered(
      env, device_android ? device_android->GetJavaObject() : nullptr,
      0,  // android.bluetooth.BluetoothGatt.GATT_SUCCESS
      base::android::ConvertUTF8ToJavaString(env, uuids_space_delimited.str()));
}

void BluetoothTestAndroid::SimulateGattServicesDiscoveryError(
    BluetoothDevice* device) {
  BluetoothDeviceAndroid* device_android = nullptr;
  if (device) {
    device_android = static_cast<BluetoothDeviceAndroid*>(device);
  }

  Fakes_FakeBluetoothDeviceJni::servicesDiscovered(
      AttachCurrentThread(),
      device_android ? device_android->GetJavaObject() : nullptr,
      0x00000101,  // android.bluetooth.BluetoothGatt.GATT_FAILURE
      nullptr);
}

void BluetoothTestAndroid::SimulateGattCharacteristic(
    BluetoothRemoteGattService* service,
    const std::string& uuid,
    int properties) {
  BluetoothRemoteGattServiceAndroid* service_android =
      static_cast<BluetoothRemoteGattServiceAndroid*>(service);
  JNIEnv* env = AttachCurrentThread();

  Fakes_FakeBluetoothGattServiceJni::addCharacteristic(
      env, service_android->GetJavaObject(),
      base::android::ConvertUTF8ToJavaString(env, uuid), properties);
}

void BluetoothTestAndroid::RememberCharacteristicForSubsequentAction(
    BluetoothRemoteGattCharacteristic* characteristic) {
  BluetoothRemoteGattCharacteristicAndroid* characteristic_android =
      static_cast<BluetoothRemoteGattCharacteristicAndroid*>(characteristic);

  Fakes_FakeBluetoothGattCharacteristicJni::
      rememberCharacteristicForSubsequentAction(
          AttachCurrentThread(), characteristic_android->GetJavaObject());
}

void BluetoothTestAndroid::RememberCCCDescriptorForSubsequentAction(
    BluetoothRemoteGattCharacteristic* characteristic) {
  remembered_ccc_descriptor_ =
      characteristic
          ->GetDescriptorsByUUID(BluetoothRemoteGattDescriptor::
                                     ClientCharacteristicConfigurationUuid())
          .at(0);
  DCHECK(remembered_ccc_descriptor_);
  RememberDescriptorForSubsequentAction(remembered_ccc_descriptor_);
}

void BluetoothTestAndroid::SimulateGattNotifySessionStarted(
    BluetoothRemoteGattCharacteristic* characteristic) {
  BluetoothRemoteGattDescriptorAndroid* descriptor_android = nullptr;
  if (characteristic) {
    descriptor_android = static_cast<BluetoothRemoteGattDescriptorAndroid*>(
        characteristic
            ->GetDescriptorsByUUID(BluetoothRemoteGattDescriptor::
                                       ClientCharacteristicConfigurationUuid())
            .at(0));
  }
  Fakes_FakeBluetoothGattDescriptorJni::valueWrite(
      AttachCurrentThread(),
      descriptor_android ? descriptor_android->GetJavaObject() : nullptr,
      0);  // android.bluetooth.BluetoothGatt.GATT_SUCCESS
}

void BluetoothTestAndroid::SimulateGattNotifySessionStartError(
    BluetoothRemoteGattCharacteristic* characteristic,
    BluetoothGattService::GattErrorCode error_code) {
  BluetoothRemoteGattDescriptorAndroid* descriptor_android = nullptr;
  if (characteristic) {
    descriptor_android = static_cast<BluetoothRemoteGattDescriptorAndroid*>(
        characteristic
            ->GetDescriptorsByUUID(BluetoothRemoteGattDescriptor::
                                       ClientCharacteristicConfigurationUuid())
            .at(0));
  }
  Fakes_FakeBluetoothGattDescriptorJni::valueWrite(
      AttachCurrentThread(),
      descriptor_android ? descriptor_android->GetJavaObject() : nullptr,
      BluetoothRemoteGattServiceAndroid::GetAndroidErrorCode(error_code));
}

void BluetoothTestAndroid::SimulateGattNotifySessionStopped(
    BluetoothRemoteGattCharacteristic* characteristic) {
  BluetoothRemoteGattDescriptorAndroid* descriptor_android = nullptr;
  if (characteristic) {
    descriptor_android = static_cast<BluetoothRemoteGattDescriptorAndroid*>(
        characteristic
            ->GetDescriptorsByUUID(BluetoothRemoteGattDescriptor::
                                       ClientCharacteristicConfigurationUuid())
            .at(0));
  }
  Fakes_FakeBluetoothGattDescriptorJni::valueWrite(
      AttachCurrentThread(),
      descriptor_android ? descriptor_android->GetJavaObject() : nullptr,
      0);  // android.bluetooth.BluetoothGatt.GATT_SUCCESS
}

void BluetoothTestAndroid::SimulateGattNotifySessionStopError(
    BluetoothRemoteGattCharacteristic* characteristic,
    BluetoothGattService::GattErrorCode error_code) {
  BluetoothRemoteGattDescriptorAndroid* descriptor_android = nullptr;
  if (characteristic) {
    descriptor_android = static_cast<BluetoothRemoteGattDescriptorAndroid*>(
        characteristic
            ->GetDescriptorsByUUID(BluetoothRemoteGattDescriptor::
                                       ClientCharacteristicConfigurationUuid())
            .at(0));
  }
  Fakes_FakeBluetoothGattDescriptorJni::valueWrite(
      AttachCurrentThread(),
      descriptor_android ? descriptor_android->GetJavaObject() : nullptr,
      BluetoothRemoteGattServiceAndroid::GetAndroidErrorCode(error_code));
}

void BluetoothTestAndroid::
    SimulateGattCharacteristicSetNotifyWillFailSynchronouslyOnce(
        BluetoothRemoteGattCharacteristic* characteristic) {
  BluetoothRemoteGattCharacteristicAndroid* characteristic_android =
      static_cast<BluetoothRemoteGattCharacteristicAndroid*>(characteristic);
  JNIEnv* env = AttachCurrentThread();

  Fakes_FakeBluetoothGattCharacteristicJni::
      setCharacteristicNotificationWillFailSynchronouslyOnce(
          env, characteristic_android->GetJavaObject());
}

void BluetoothTestAndroid::SimulateGattCharacteristicChanged(
    BluetoothRemoteGattCharacteristic* characteristic,
    const std::vector<uint8_t>& value) {
  BluetoothRemoteGattCharacteristicAndroid* characteristic_android =
      static_cast<BluetoothRemoteGattCharacteristicAndroid*>(characteristic);
  JNIEnv* env = AttachCurrentThread();

  Fakes_FakeBluetoothGattCharacteristicJni::valueChanged(
      env,
      characteristic_android ? characteristic_android->GetJavaObject()
                             : nullptr,
      base::android::ToJavaByteArray(env, value));
}

void BluetoothTestAndroid::SimulateGattCharacteristicRead(
    BluetoothRemoteGattCharacteristic* characteristic,
    const std::vector<uint8_t>& value) {
  BluetoothRemoteGattCharacteristicAndroid* characteristic_android =
      static_cast<BluetoothRemoteGattCharacteristicAndroid*>(characteristic);
  JNIEnv* env = AttachCurrentThread();

  Fakes_FakeBluetoothGattCharacteristicJni::valueRead(
      env,
      characteristic_android ? characteristic_android->GetJavaObject()
                             : nullptr,
      0,  // android.bluetooth.BluetoothGatt.GATT_SUCCESS
      base::android::ToJavaByteArray(env, value));
}

void BluetoothTestAndroid::SimulateGattCharacteristicReadError(
    BluetoothRemoteGattCharacteristic* characteristic,
    BluetoothGattService::GattErrorCode error_code) {
  BluetoothRemoteGattCharacteristicAndroid* characteristic_android =
      static_cast<BluetoothRemoteGattCharacteristicAndroid*>(characteristic);
  JNIEnv* env = AttachCurrentThread();
  std::vector<uint8_t> empty_value;

  Fakes_FakeBluetoothGattCharacteristicJni::valueRead(
      env, characteristic_android->GetJavaObject(),
      BluetoothRemoteGattServiceAndroid::GetAndroidErrorCode(error_code),
      base::android::ToJavaByteArray(env, empty_value));
}

void BluetoothTestAndroid::
    SimulateGattCharacteristicReadWillFailSynchronouslyOnce(
        BluetoothRemoteGattCharacteristic* characteristic) {
  BluetoothRemoteGattCharacteristicAndroid* characteristic_android =
      static_cast<BluetoothRemoteGattCharacteristicAndroid*>(characteristic);
  JNIEnv* env = AttachCurrentThread();

  Fakes_FakeBluetoothGattCharacteristicJni::
      setReadCharacteristicWillFailSynchronouslyOnce(
          env, characteristic_android->GetJavaObject());
}

void BluetoothTestAndroid::SimulateGattCharacteristicWrite(
    BluetoothRemoteGattCharacteristic* characteristic) {
  BluetoothRemoteGattCharacteristicAndroid* characteristic_android =
      static_cast<BluetoothRemoteGattCharacteristicAndroid*>(characteristic);
  Fakes_FakeBluetoothGattCharacteristicJni::valueWrite(
      AttachCurrentThread(),
      characteristic_android ? characteristic_android->GetJavaObject()
                             : nullptr,
      0);  // android.bluetooth.BluetoothGatt.GATT_SUCCESS
}

void BluetoothTestAndroid::SimulateGattCharacteristicWriteError(
    BluetoothRemoteGattCharacteristic* characteristic,
    BluetoothGattService::GattErrorCode error_code) {
  BluetoothRemoteGattCharacteristicAndroid* characteristic_android =
      static_cast<BluetoothRemoteGattCharacteristicAndroid*>(characteristic);
  Fakes_FakeBluetoothGattCharacteristicJni::valueWrite(
      AttachCurrentThread(), characteristic_android->GetJavaObject(),
      BluetoothRemoteGattServiceAndroid::GetAndroidErrorCode(error_code));
}

void BluetoothTestAndroid::
    SimulateGattCharacteristicWriteWillFailSynchronouslyOnce(
        BluetoothRemoteGattCharacteristic* characteristic) {
  BluetoothRemoteGattCharacteristicAndroid* characteristic_android =
      static_cast<BluetoothRemoteGattCharacteristicAndroid*>(characteristic);
  Fakes_FakeBluetoothGattCharacteristicJni::
      setWriteCharacteristicWillFailSynchronouslyOnce(
          AttachCurrentThread(), characteristic_android->GetJavaObject());
}

void BluetoothTestAndroid::SimulateGattDescriptor(
    BluetoothRemoteGattCharacteristic* characteristic,
    const std::string& uuid) {
  BluetoothRemoteGattCharacteristicAndroid* characteristic_android =
      static_cast<BluetoothRemoteGattCharacteristicAndroid*>(characteristic);
  JNIEnv* env = AttachCurrentThread();

  Fakes_FakeBluetoothGattCharacteristicJni::addDescriptor(
      env, characteristic_android->GetJavaObject(),
      base::android::ConvertUTF8ToJavaString(env, uuid));
}

void BluetoothTestAndroid::RememberDescriptorForSubsequentAction(
    BluetoothRemoteGattDescriptor* descriptor) {
  BluetoothRemoteGattDescriptorAndroid* descriptor_android =
      static_cast<BluetoothRemoteGattDescriptorAndroid*>(descriptor);

  Fakes_FakeBluetoothGattDescriptorJni::rememberDescriptorForSubsequentAction(
      AttachCurrentThread(), descriptor_android->GetJavaObject());
}

void BluetoothTestAndroid::SimulateGattDescriptorRead(
    BluetoothRemoteGattDescriptor* descriptor,
    const std::vector<uint8_t>& value) {
  BluetoothRemoteGattDescriptorAndroid* descriptor_android =
      static_cast<BluetoothRemoteGattDescriptorAndroid*>(descriptor);
  JNIEnv* env = AttachCurrentThread();

  Fakes_FakeBluetoothGattDescriptorJni::valueRead(
      env, descriptor_android ? descriptor_android->GetJavaObject() : nullptr,
      0,  // android.bluetooth.BluetoothGatt.GATT_SUCCESS
      base::android::ToJavaByteArray(env, value));
}

void BluetoothTestAndroid::SimulateGattDescriptorReadError(
    BluetoothRemoteGattDescriptor* descriptor,
    BluetoothGattService::GattErrorCode error_code) {
  BluetoothRemoteGattDescriptorAndroid* descriptor_android =
      static_cast<BluetoothRemoteGattDescriptorAndroid*>(descriptor);
  JNIEnv* env = AttachCurrentThread();
  std::vector<uint8_t> empty_value;

  Fakes_FakeBluetoothGattDescriptorJni::valueRead(
      env, descriptor_android->GetJavaObject(),
      BluetoothRemoteGattServiceAndroid::GetAndroidErrorCode(error_code),
      base::android::ToJavaByteArray(env, empty_value));
}

void BluetoothTestAndroid::SimulateGattDescriptorReadWillFailSynchronouslyOnce(
    BluetoothRemoteGattDescriptor* descriptor) {
  BluetoothRemoteGattDescriptorAndroid* descriptor_android =
      static_cast<BluetoothRemoteGattDescriptorAndroid*>(descriptor);
  JNIEnv* env = AttachCurrentThread();

  Fakes_FakeBluetoothGattDescriptorJni::
      setReadDescriptorWillFailSynchronouslyOnce(
          env, descriptor_android->GetJavaObject());
}

void BluetoothTestAndroid::SimulateGattDescriptorWrite(
    BluetoothRemoteGattDescriptor* descriptor) {
  BluetoothRemoteGattDescriptorAndroid* descriptor_android =
      static_cast<BluetoothRemoteGattDescriptorAndroid*>(descriptor);
  Fakes_FakeBluetoothGattDescriptorJni::valueWrite(
      AttachCurrentThread(),
      descriptor_android ? descriptor_android->GetJavaObject() : nullptr,
      0);  // android.bluetooth.BluetoothGatt.GATT_SUCCESS
}

void BluetoothTestAndroid::SimulateGattDescriptorWriteError(
    BluetoothRemoteGattDescriptor* descriptor,
    BluetoothGattService::GattErrorCode error_code) {
  BluetoothRemoteGattDescriptorAndroid* descriptor_android =
      static_cast<BluetoothRemoteGattDescriptorAndroid*>(descriptor);
  Fakes_FakeBluetoothGattDescriptorJni::valueWrite(
      AttachCurrentThread(), descriptor_android->GetJavaObject(),
      BluetoothRemoteGattServiceAndroid::GetAndroidErrorCode(error_code));
}

void BluetoothTestAndroid::SimulateGattDescriptorWriteWillFailSynchronouslyOnce(
    BluetoothRemoteGattDescriptor* descriptor) {
  BluetoothRemoteGattDescriptorAndroid* descriptor_android =
      static_cast<BluetoothRemoteGattDescriptorAndroid*>(descriptor);
  Fakes_FakeBluetoothGattDescriptorJni::
      setWriteDescriptorWillFailSynchronouslyOnce(
          AttachCurrentThread(), descriptor_android->GetJavaObject());
}

void BluetoothTestAndroid::FailNextServiceConnection(
    BluetoothDevice* device,
    const std::string& error_message) {
  BluetoothDeviceAndroid* device_android =
      static_cast<BluetoothDeviceAndroid*>(device);
  Fakes_FakeBluetoothDeviceJni::failNextServiceConnection(
      AttachCurrentThread(), device_android->GetJavaObject(), error_message);
}

std::vector<uint8_t> BluetoothTestAndroid::GetSentBytes(
    BluetoothSocket* socket) {
  BluetoothSocketAndroid* socket_android =
      static_cast<BluetoothSocketAndroid*>(socket);
  ScopedJavaLocalRef<JArray<int8_t>> j_sent_bytes =
      Fakes_FakeBluetoothSocketJni::getSentBytes(
          AttachCurrentThread(), socket_android->GetJavaObject());
  std::vector<uint8_t> sent_bytes;
  base::android::JavaByteArrayToByteVector(AttachCurrentThread(), j_sent_bytes,
                                           &sent_bytes);
  return sent_bytes;
}

void BluetoothTestAndroid::SetReceivedBytes(BluetoothSocket* socket,
                                            const std::vector<uint8_t>& bytes) {
  BluetoothSocketAndroid* socket_android =
      static_cast<BluetoothSocketAndroid*>(socket);
  ScopedJavaLocalRef<JArray<int8_t>> j_bytes =
      base::android::ToJavaByteArray(AttachCurrentThread(), bytes);
  Fakes_FakeBluetoothSocketJni::setReceivedBytes(
      AttachCurrentThread(), socket_android->GetJavaObject(), j_bytes);
}

void BluetoothTestAndroid::FailNextOperation(BluetoothSocket* socket,
                                             const std::string& error_message) {
  BluetoothSocketAndroid* socket_android =
      static_cast<BluetoothSocketAndroid*>(socket);
  Fakes_FakeBluetoothSocketJni::setNextOperationExceptionMessage(
      AttachCurrentThread(), socket_android->GetJavaObject(), error_message);
}

void BluetoothTestAndroid::OnFakeBluetoothDeviceConnectGattCalled(
    bool created_gatt) {
  if (created_gatt) {
    gatt_open_connections_++;
  }
  gatt_connection_attempts_++;
}

void BluetoothTestAndroid::OnFakeBluetoothGattDisconnect() {
  gatt_disconnection_attempts_++;
}

void BluetoothTestAndroid::OnFakeBluetoothGattClose() {
  gatt_open_connections_--;

  // close implies disconnect
  gatt_disconnection_attempts_++;
}

void BluetoothTestAndroid::OnFakeBluetoothGattDiscoverServices() {
  gatt_discovery_attempts_++;
}

void BluetoothTestAndroid::OnFakeBluetoothGattSetCharacteristicNotification() {
  gatt_notify_characteristic_attempts_++;
}

void BluetoothTestAndroid::OnFakeBluetoothGattReadCharacteristic() {
  gatt_read_characteristic_attempts_++;
}

void BluetoothTestAndroid::OnFakeBluetoothGattWriteCharacteristic(
    JNIEnv* env,
    JavaRef<JArray<int8_t>> value) {
  gatt_write_characteristic_attempts_++;
  base::android::JavaByteArrayToByteVector(env, value, &last_write_value_);
}

void BluetoothTestAndroid::OnFakeBluetoothGattReadDescriptor() {
  gatt_read_descriptor_attempts_++;
}

void BluetoothTestAndroid::OnFakeBluetoothGattWriteDescriptor(
    JNIEnv* env,
    JavaRef<JArray<int8_t>> value) {
  gatt_write_descriptor_attempts_++;
  base::android::JavaByteArrayToByteVector(env, value, &last_write_value_);
}

void BluetoothTestAndroid::OnFakeAdapterStateChanged(const bool powered) {
  // Delegate to the real implementation if the adapter is still alive.
  if (adapter_) {
    static_cast<BluetoothAdapterAndroid*>(adapter_.get())
        ->OnAdapterStateChanged(powered);
  }
}

}  // namespace device

DEFINE_JNI(Fakes)
