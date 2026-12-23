// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/services/sharing/nearby/platform/bluetooth_classic_medium.h"

#include <atomic>
#include <memory>
#include <optional>
#include <string>

#include "base/barrier_closure.h"
#include "base/cancelable_callback.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/services/sharing/nearby/test_support/fake_adapter.h"
#include "components/cross_device/nearby/nearby_features.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "mojo/public/cpp/bindings/shared_remote.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace nearby::chrome {

namespace {
const char kDeviceAddress1[] = "DeviceAddress1";
const char kDeviceAddress2[] = "DeviceAddress2";
const char kDeviceName1[] = "DeviceName1";
const char kDeviceName2[] = "DeviceName2";
// Names intentionally exceed the small-string optimization buffer and differ in
// length so concurrent updates exercise heap-allocated string replacement.
const char kLongDeviceName1[] =
    "LongBluetoothDeviceNameOneExceedingSmallStringOptimization";
const char kLongDeviceName2[] =
    "LongBluetoothDeviceNameTwoExceedingSmallStringOptimization_Updated";
const char kNearbySharingServiceName[] = "NearbySharing";
const base::TimeDelta kStaleDeviceTimeout = base::Seconds(20);

}  // namespace

class BluetoothClassicMediumTest : public testing::Test {
 public:
  BluetoothClassicMediumTest() = default;
  ~BluetoothClassicMediumTest() override = default;
  BluetoothClassicMediumTest(const BluetoothClassicMediumTest&) = delete;
  BluetoothClassicMediumTest& operator=(const BluetoothClassicMediumTest&) =
      delete;

  void SetUp() override {
    auto fake_adapter = std::make_unique<bluetooth::FakeAdapter>();
    fake_adapter_ = fake_adapter.get();

    mojo::PendingRemote<bluetooth::mojom::Adapter> pending_adapter;

    mojo::MakeSelfOwnedReceiver(
        std::move(fake_adapter),
        pending_adapter.InitWithNewPipeAndPassReceiver());

    remote_adapter_.Bind(std::move(pending_adapter),
                         /*bind_task_runner=*/nullptr);

    bluetooth_classic_medium_ =
        std::make_unique<BluetoothClassicMedium>(remote_adapter_);

    discovery_callback_ = CreateDiscoveryCallback();
  }

 protected:
  BluetoothClassicMedium::DiscoveryCallback CreateDiscoveryCallback() {
    return {.device_discovered_cb =
                [this](api::BluetoothDevice& device) {
                  last_device_discovered_ = &device;
                  std::move(on_device_discovered_callback_).Run();
                },
            .device_name_changed_cb =
                [this](api::BluetoothDevice& device) {
                  last_device_name_changed_ = &device;
                  std::move(on_device_name_changed_callback_).Run();
                },
            .device_lost_cb =
                [this](api::BluetoothDevice& device) {
                  EXPECT_EQ(expected_last_device_lost_, &device);
                  std::move(on_device_lost_callback_).Run();
                }};
  }

  void StartDiscovery() {
    EXPECT_FALSE(fake_adapter_->IsDiscoverySessionActive());
    EXPECT_TRUE(
        bluetooth_classic_medium_->StartDiscovery(CreateDiscoveryCallback()));
    EXPECT_TRUE(fake_adapter_->IsDiscoverySessionActive());
  }

  void StopDiscovery() {
    base::RunLoop run_loop;
    fake_adapter_->SetDiscoverySessionDestroyedCallback(run_loop.QuitClosure());
    EXPECT_TRUE(bluetooth_classic_medium_->StopDiscovery());
    run_loop.Run();

    EXPECT_FALSE(fake_adapter_->IsDiscoverySessionActive());
  }

  void NotifyDeviceAdded(const std::string& address, const std::string& name) {
    base::RunLoop run_loop;
    on_device_discovered_callback_ = run_loop.QuitClosure();
    fake_adapter_->NotifyDeviceAdded(CreateDeviceInfo(address, name));
    run_loop.Run();
  }

  void NotifyDeviceChanged(const std::string& address,
                           const std::string& name) {
    base::RunLoop run_loop;
    on_device_name_changed_callback_ = run_loop.QuitClosure();
    fake_adapter_->NotifyDeviceChanged(CreateDeviceInfo(address, name));
    run_loop.Run();
  }

  void NotifyDeviceRemoved(const std::string& address,
                           const std::string& name) {
    base::RunLoop run_loop;
    on_device_lost_callback_ = run_loop.QuitClosure();
    fake_adapter_->NotifyDeviceRemoved(CreateDeviceInfo(address, name));
    run_loop.Run();
  }

  const device::BluetoothUUID nearby_sharing_service_uuid_ =
      device::BluetoothUUID("a82efa21-ae5c-3dde-9bbc-f16da7b16c5a");

  raw_ptr<bluetooth::FakeAdapter> fake_adapter_;
  mojo::SharedRemote<bluetooth::mojom::Adapter> remote_adapter_;
  std::unique_ptr<BluetoothClassicMedium> bluetooth_classic_medium_;
  BluetoothClassicMedium::DiscoveryCallback discovery_callback_;

  raw_ptr<api::BluetoothDevice, DanglingUntriaged> last_device_discovered_ =
      nullptr;
  raw_ptr<api::BluetoothDevice, DanglingUntriaged> last_device_name_changed_ =
      nullptr;
  raw_ptr<api::BluetoothDevice, DanglingUntriaged> expected_last_device_lost_ =
      nullptr;

  base::OnceClosure on_device_discovered_callback_;
  base::OnceClosure on_device_name_changed_callback_;
  base::OnceClosure on_device_lost_callback_;

  bluetooth::mojom::DeviceInfoPtr CreateDeviceInfo(const std::string& address,
                                                   const std::string& name) {
    auto device_info = bluetooth::mojom::DeviceInfo::New();
    device_info->address = address;
    device_info->name = name;
    device_info->name_for_display = name;
    return device_info;
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

TEST_F(BluetoothClassicMediumTest, TestDiscovery_StartDiscoveryError) {
  fake_adapter_->SetShouldDiscoverySucceed(false);
  EXPECT_FALSE(fake_adapter_->IsDiscoverySessionActive());
  EXPECT_FALSE(bluetooth_classic_medium_->StartDiscovery(
      std::move(discovery_callback_)));
  EXPECT_FALSE(fake_adapter_->IsDiscoverySessionActive());
}

TEST_F(BluetoothClassicMediumTest,
       TestDiscovery_BluetoothClassicScanningFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{
          ::features::kEnableNearbyBluetoothClassicScanning});

  // When classic scanning flag is disabled, Discovery will fail.
  fake_adapter_->SetShouldDiscoverySucceed(true);
  EXPECT_FALSE(fake_adapter_->IsDiscoverySessionActive());
  EXPECT_FALSE(bluetooth_classic_medium_->StartDiscovery(
      std::move(discovery_callback_)));
  EXPECT_FALSE(fake_adapter_->IsDiscoverySessionActive());
}

TEST_F(BluetoothClassicMediumTest,
       TestDiscovery_BluetoothClassicScanningFlagEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{::features::kEnableNearbyBluetoothClassicScanning},
      /*disabled_features=*/{});

  // When classic scanning flag is enabled, normal Discovery operation is not
  // impacted.
  fake_adapter_->SetShouldDiscoverySucceed(false);
  EXPECT_FALSE(fake_adapter_->IsDiscoverySessionActive());
  EXPECT_FALSE(bluetooth_classic_medium_->StartDiscovery(
      std::move(discovery_callback_)));
  EXPECT_FALSE(fake_adapter_->IsDiscoverySessionActive());

  fake_adapter_->SetShouldDiscoverySucceed(true);
  EXPECT_TRUE(bluetooth_classic_medium_->StartDiscovery(
      std::move(discovery_callback_)));
  EXPECT_TRUE(fake_adapter_->IsDiscoverySessionActive());
}

TEST_F(BluetoothClassicMediumTest,
       TestDiscovery_GetRemoteDevice_GetUndiscovered) {
  StartDiscovery();

  EXPECT_TRUE(bluetooth_classic_medium_->GetRemoteDevice(kDeviceAddress1));

  StopDiscovery();
}

TEST_F(BluetoothClassicMediumTest,
       TestDiscovery_DeviceDiscovered_BluetoothClassicDevice) {
  StartDiscovery();

  NotifyDeviceAdded(kDeviceAddress1, kDeviceName1);
  EXPECT_TRUE(bluetooth_classic_medium_->GetRemoteDevice(kDeviceAddress1));
  EXPECT_EQ(last_device_discovered_,
            bluetooth_classic_medium_->GetRemoteDevice(kDeviceAddress1));
  EXPECT_EQ(kDeviceName1, last_device_discovered_->GetName());

  auto* first_device_discovered = last_device_discovered_.get();

  NotifyDeviceAdded(kDeviceAddress2, kDeviceName2);
  EXPECT_TRUE(bluetooth_classic_medium_->GetRemoteDevice(kDeviceAddress2));
  EXPECT_EQ(last_device_discovered_,
            bluetooth_classic_medium_->GetRemoteDevice(kDeviceAddress2));
  EXPECT_EQ(kDeviceName2, last_device_discovered_->GetName());

  EXPECT_NE(first_device_discovered, last_device_discovered_);

  StopDiscovery();
}

TEST_F(BluetoothClassicMediumTest, TestDiscovery_StaleDeviceRemoved) {
  StartDiscovery();

  bool device_lost_called = false;
  on_device_lost_callback_ =
      base::BindOnce([](bool* called) { *called = true; }, &device_lost_called);

  task_environment_.FastForwardBy(0.75 * kStaleDeviceTimeout);
  EXPECT_FALSE(device_lost_called);

  NotifyDeviceAdded(kDeviceAddress1, kDeviceName1);
  EXPECT_TRUE(bluetooth_classic_medium_->GetRemoteDevice(kDeviceAddress1));
  EXPECT_EQ(last_device_discovered_,
            bluetooth_classic_medium_->GetRemoteDevice(kDeviceAddress1));
  EXPECT_EQ(kDeviceName1, last_device_discovered_->GetName());
  expected_last_device_lost_ = last_device_discovered_;

  // Trigger an adapter event before the device times out. Verify that the
  // device's time is renewed.
  task_environment_.FastForwardBy(0.75 * kStaleDeviceTimeout);
  EXPECT_FALSE(device_lost_called);
  NotifyDeviceChanged(kDeviceAddress1, kDeviceName2);
  task_environment_.FastForwardBy(0.75 * kStaleDeviceTimeout);
  EXPECT_FALSE(device_lost_called);

  // Wait for the device to time out. Verify that it is reported lost.
  task_environment_.FastForwardBy(1.5 * kStaleDeviceTimeout);
  EXPECT_TRUE(device_lost_called);

  StopDiscovery();
}

TEST_F(BluetoothClassicMediumTest,
       TestDiscovery_DeviceDiscovered_BleAdvertisement) {
  StartDiscovery();

  on_device_discovered_callback_ = base::BindOnce([]() { FAIL(); });

  // Do not set |name|. This reflects Chrome's usual representation of a BLE
  // advertisement.
  auto device_info = bluetooth::mojom::DeviceInfo::New();
  device_info->address = kDeviceAddress1;
  device_info->name_for_display = kDeviceAddress1;

  fake_adapter_->NotifyDeviceAdded(std::move(device_info));

  EXPECT_FALSE(last_device_discovered_);

  StopDiscovery();
}

TEST_F(BluetoothClassicMediumTest, TestDiscovery_DeviceNameChanged) {
  StartDiscovery();

  NotifyDeviceAdded(kDeviceAddress1, kDeviceName1);
  EXPECT_EQ(kDeviceName1, last_device_discovered_->GetName());

  NotifyDeviceChanged(kDeviceAddress1, kDeviceName2);
  EXPECT_EQ(kDeviceName2, last_device_name_changed_->GetName());

  EXPECT_EQ(last_device_name_changed_, last_device_discovered_);

  // It is possible for DeviceChanged to trigger without a name change. This
  // previously caused a name change event. Here we verify if the name
  // does not change then we do not see the name change event.
  last_device_name_changed_ = nullptr;
  // We have to call NotifyDeviceChanged directly since we don't expect the
  // callback to be invoked.
  base::RunLoop run_loop;
  fake_adapter_->NotifyDeviceChanged(
      CreateDeviceInfo(kDeviceAddress1, kDeviceName2));
  run_loop.RunUntilIdle();
  EXPECT_EQ(nullptr, last_device_name_changed_.get());

  StopDiscovery();
}

TEST_F(BluetoothClassicMediumTest, TestDiscovery_DeviceLost) {
  StartDiscovery();

  NotifyDeviceAdded(kDeviceAddress1, kDeviceName1);
  EXPECT_EQ(kDeviceName1, last_device_discovered_->GetName());

  expected_last_device_lost_ = last_device_discovered_;
  NotifyDeviceRemoved(kDeviceAddress1, kDeviceName1);

  StopDiscovery();
}

TEST_F(BluetoothClassicMediumTest, TestConnectToService_Success) {
  StartDiscovery();
  NotifyDeviceAdded(kDeviceAddress1, kDeviceName1);
  StopDiscovery();

  fake_adapter_->AllowConnectionForAddressAndUuidPair(
      kDeviceAddress1, nearby_sharing_service_uuid_);

  auto cancellation_flag = std::make_unique<CancellationFlag>();
  auto bluetooth_socket = bluetooth_classic_medium_->ConnectToService(
      *last_device_discovered_, nearby_sharing_service_uuid_.value(),
      cancellation_flag.get());
  EXPECT_EQ(last_device_discovered_, bluetooth_socket->GetRemoteDevice());

  EXPECT_TRUE(bluetooth_socket->Close().Ok());
}

TEST_F(BluetoothClassicMediumTest,
       TestConnectToService_CancelledByCancellationFlag) {
  StartDiscovery();
  NotifyDeviceAdded(kDeviceAddress1, kDeviceName1);
  StopDiscovery();

  fake_adapter_->AllowConnectionForAddressAndUuidPair(
      kDeviceAddress1, nearby_sharing_service_uuid_);

  auto cancellation_flag = std::make_unique<CancellationFlag>();
  cancellation_flag->Cancel();

  EXPECT_FALSE(bluetooth_classic_medium_->ConnectToService(
      *last_device_discovered_, nearby_sharing_service_uuid_.value(),
      cancellation_flag.get()));
}

TEST_F(BluetoothClassicMediumTest, TestConnectToService_Failure) {
  StartDiscovery();
  NotifyDeviceAdded(kDeviceAddress1, kDeviceName1);
  NotifyDeviceAdded(kDeviceAddress2, kDeviceName2);
  StopDiscovery();

  // Do not allow "Device 2".
  fake_adapter_->AllowConnectionForAddressAndUuidPair(
      kDeviceAddress1, nearby_sharing_service_uuid_);

  EXPECT_FALSE(bluetooth_classic_medium_->ConnectToService(
      *last_device_discovered_, nearby_sharing_service_uuid_.value(), nullptr));
}

TEST_F(BluetoothClassicMediumTest, TestListenForService_Success) {
  fake_adapter_->AllowIncomingConnectionForServiceNameAndUuidPair(
      kNearbySharingServiceName, nearby_sharing_service_uuid_);

  EXPECT_TRUE(bluetooth_classic_medium_->ListenForService(
      kNearbySharingServiceName, nearby_sharing_service_uuid_.value()));
}

TEST_F(BluetoothClassicMediumTest,
       TestDiscovery_GetRemoteDevice_SurvivesStaleDeviceRemoval) {
  StartDiscovery();

  // Obtain a placeholder via GetRemoteDevice() (e.g., from a BLE advertisement
  // embedding a BT Classic MAC address).
  api::BluetoothDevice* remote_device =
      bluetooth_classic_medium_->GetRemoteDevice(kDeviceAddress1);
  ASSERT_TRUE(remote_device);
  EXPECT_EQ(kDeviceAddress1, remote_device->GetMacAddress());

  // When the device is later observed over BT Classic, device_discovered_cb
  // should fire with the same stable pointer.
  NotifyDeviceAdded(kDeviceAddress1, kDeviceName1);
  EXPECT_EQ(remote_device, last_device_discovered_.get());
  EXPECT_EQ(kDeviceName1, remote_device->GetName());

  bool device_lost_called = false;
  expected_last_device_lost_ = remote_device;
  on_device_lost_callback_ =
      base::BindOnce([](bool* called) { *called = true; }, &device_lost_called);

  // Advance past the stale timeout so RemoveStaleBluetoothDevices() fires
  // device_lost_cb without freeing the BluetoothDevice.
  task_environment_.FastForwardBy(1.5 * kStaleDeviceTimeout);
  EXPECT_TRUE(device_lost_called);

  // Dereferencing the previously vended pointer must remain safe (no UAF).
  EXPECT_EQ(kDeviceAddress1, remote_device->GetMacAddress());
  EXPECT_EQ(kDeviceName1, remote_device->GetName());

  // Re-discovering the device fires device_discovered_cb again with the same
  // stable pointer.
  last_device_discovered_ = nullptr;
  NotifyDeviceAdded(kDeviceAddress1, kDeviceName2);
  EXPECT_EQ(remote_device, last_device_discovered_.get());
  EXPECT_EQ(kDeviceName2, remote_device->GetName());

  StopDiscovery();
}

TEST_F(BluetoothClassicMediumTest,
       TestDiscovery_GetRemoteDevice_SurvivesDeviceRemoved) {
  StartDiscovery();

  api::BluetoothDevice* remote_device =
      bluetooth_classic_medium_->GetRemoteDevice(kDeviceAddress1);
  ASSERT_TRUE(remote_device);

  NotifyDeviceAdded(kDeviceAddress1, kDeviceName1);
  EXPECT_EQ(remote_device, last_device_discovered_.get());

  expected_last_device_lost_ = remote_device;
  NotifyDeviceRemoved(kDeviceAddress1, kDeviceName1);

  // Dereferencing the previously vended pointer must remain safe (no UAF).
  EXPECT_EQ(kDeviceAddress1, remote_device->GetMacAddress());
  EXPECT_EQ(kDeviceName1, remote_device->GetName());

  // A duplicate DeviceRemoved without re-discovery must not fire
  // device_lost_cb again. The subsequent NotifyDeviceAdded() runs over the same
  // ordered Mojo observer pipe, ensuring DeviceRemoved is processed first.
  on_device_lost_callback_ = base::BindOnce([]() { FAIL(); });
  fake_adapter_->NotifyDeviceRemoved(
      CreateDeviceInfo(kDeviceAddress1, kDeviceName1));

  // Re-discovering the device fires device_discovered_cb again with the same
  // stable pointer.
  last_device_discovered_ = nullptr;
  NotifyDeviceAdded(kDeviceAddress1, kDeviceName2);
  EXPECT_EQ(remote_device, last_device_discovered_.get());
  EXPECT_EQ(kDeviceName2, remote_device->GetName());

  StopDiscovery();
}

TEST_F(BluetoothClassicMediumTest,
       TestDiscovery_GetRemoteDevice_PlaceholderNotLostOnDeviceRemoved) {
  StartDiscovery();

  api::BluetoothDevice* remote_device =
      bluetooth_classic_medium_->GetRemoteDevice(kDeviceAddress1);
  ASSERT_TRUE(remote_device);

  on_device_lost_callback_ = base::BindOnce([]() { FAIL(); });
  fake_adapter_->NotifyDeviceRemoved(
      CreateDeviceInfo(kDeviceAddress1, kDeviceName1));

  // Flush the ordered Mojo observer pipe with an unrelated device discovery so
  // DeviceRemoved() above is guaranteed to have executed.
  NotifyDeviceAdded(kDeviceAddress2, kDeviceName2);

  EXPECT_EQ(kDeviceAddress1, remote_device->GetMacAddress());

  StopDiscovery();
}

TEST_F(BluetoothClassicMediumTest,
       TestDiscovery_RestartDiscoveryPreservesDevicePointers) {
  StartDiscovery();
  NotifyDeviceAdded(kDeviceAddress1, kDeviceName1);
  api::BluetoothDevice* first_session_device = last_device_discovered_.get();
  ASSERT_TRUE(first_session_device);
  StopDiscovery();

  // Restarting discovery must not free previously vended BluetoothDevice
  // instances, and re-observing the device must fire device_discovered_cb with
  // the same stable pointer.
  StartDiscovery();
  EXPECT_EQ(kDeviceAddress1, first_session_device->GetMacAddress());
  EXPECT_EQ(kDeviceName1, first_session_device->GetName());

  last_device_discovered_ = nullptr;
  NotifyDeviceAdded(kDeviceAddress1, kDeviceName2);
  EXPECT_EQ(first_session_device, last_device_discovered_.get());
  EXPECT_EQ(kDeviceName2, first_session_device->GetName());

  StopDiscovery();
}

TEST_F(BluetoothClassicMediumTest,
       TestConnectToService_RemoteDeviceSurvivesRestartDiscovery) {
  StartDiscovery();
  NotifyDeviceAdded(kDeviceAddress1, kDeviceName1);
  StopDiscovery();

  fake_adapter_->AllowConnectionForAddressAndUuidPair(
      kDeviceAddress1, nearby_sharing_service_uuid_);

  auto cancellation_flag = std::make_unique<CancellationFlag>();
  auto bluetooth_socket = bluetooth_classic_medium_->ConnectToService(
      *last_device_discovered_, nearby_sharing_service_uuid_.value(),
      cancellation_flag.get());
  ASSERT_TRUE(bluetooth_socket);

  // Restarting discovery while a socket is connected must not invalidate the
  // socket's remote device reference.
  StartDiscovery();
  EXPECT_EQ(kDeviceAddress1,
            bluetooth_socket->GetRemoteDevice()->GetMacAddress());
  EXPECT_EQ(kDeviceName1, bluetooth_socket->GetRemoteDevice()->GetName());

  base::RunLoop socket_destroyed_run_loop;
  fake_adapter_->SetSocketDestroyedCallback(
      socket_destroyed_run_loop.QuitClosure());
  EXPECT_TRUE(bluetooth_socket->Close().Ok());
  bluetooth_socket.reset();
  socket_destroyed_run_loop.Run();
  StopDiscovery();
}

TEST_F(BluetoothClassicMediumTest, TestListenForService_Failure) {
  fake_adapter_->AllowIncomingConnectionForServiceNameAndUuidPair(
      "DifferentServiceName", nearby_sharing_service_uuid_);
  fake_adapter_->AllowIncomingConnectionForServiceNameAndUuidPair(
      kNearbySharingServiceName, device::BluetoothUUID("DifferentServiceId"));

  EXPECT_FALSE(bluetooth_classic_medium_->ListenForService(
      kNearbySharingServiceName, nearby_sharing_service_uuid_.value()));
}

TEST_F(BluetoothClassicMediumTest,
       TestBluetoothDevice_ConcurrentReadsAndUpdates) {
  const base::TimeTicks time1 = base::TimeTicks::Now();
  const base::TimeTicks time2 = time1 + base::Seconds(5);
  BluetoothDevice device(CreateDeviceInfo(kDeviceAddress1, kLongDeviceName1),
                         time1);

  std::atomic<bool> stop{false};
  std::atomic<bool> first_reader_started{false};
  base::RunLoop started_loop;
  base::RepeatingClosure on_started = started_loop.QuitClosure();

  constexpr int kNumReaders = 2;
  base::RunLoop readers_done_loop;
  base::RepeatingClosure on_reader_done =
      base::BarrierClosure(kNumReaders, readers_done_loop.QuitClosure());

  for (int r = 0; r < kNumReaders; ++r) {
    base::ThreadPool::PostTaskAndReply(
        FROM_HERE, {base::MayBlock()}, base::BindLambdaForTesting([&]() {
          if (!first_reader_started.exchange(true, std::memory_order_acq_rel)) {
            on_started.Run();
          }
          while (!stop.load(std::memory_order_acquire)) {
            EXPECT_EQ(kDeviceAddress1, device.GetMacAddress());
            const std::string name = device.GetName();
            EXPECT_TRUE(name == kLongDeviceName1 || name == kLongDeviceName2);
            const std::optional<base::TimeTicks> last_seen =
                device.GetLastDiscoveredTime();
            EXPECT_TRUE(!last_seen.has_value() || *last_seen == time1 ||
                        *last_seen == time2);
          }
        }),
        on_reader_done);
  }

  started_loop.Run();

  constexpr int kIterations = 2000;
  for (int i = 0; i < kIterations; ++i) {
    switch (i % 3) {
      case 0:
        device.UpdateDevice(CreateDeviceInfo(kDeviceAddress1, kLongDeviceName2),
                            time2);
        break;
      case 1:
        device.UpdateDevice(CreateDeviceInfo(kDeviceAddress1, kLongDeviceName1),
                            time1);
        break;
      case 2:
        device.ClearLastDiscoveredTime();
        break;
    }
  }

  stop.store(true, std::memory_order_release);
  readers_done_loop.Run();
}

TEST_F(BluetoothClassicMediumTest,
       TestDiscovery_CallbacksCanReentrantlyCallGetRemoteDevice) {
  int lost_count = 0;
  BluetoothClassicMedium::DiscoveryCallback callback = {
      .device_discovered_cb =
          [this](api::BluetoothDevice& device) {
            EXPECT_EQ(&device, bluetooth_classic_medium_->GetRemoteDevice(
                                   device.GetMacAddress()));
            EXPECT_NE(nullptr, bluetooth_classic_medium_->GetRemoteDevice(
                                   "ReentrantDiscoveredAddress"));
            std::move(on_device_discovered_callback_).Run();
          },
      .device_name_changed_cb =
          [this](api::BluetoothDevice& device) {
            EXPECT_EQ(&device, bluetooth_classic_medium_->GetRemoteDevice(
                                   device.GetMacAddress()));
            EXPECT_NE(nullptr, bluetooth_classic_medium_->GetRemoteDevice(
                                   "ReentrantChangedAddress"));
            std::move(on_device_name_changed_callback_).Run();
          },
      .device_lost_cb =
          [this, &lost_count](api::BluetoothDevice& device) {
            EXPECT_EQ(&device, bluetooth_classic_medium_->GetRemoteDevice(
                                   device.GetMacAddress()));
            EXPECT_NE(nullptr, bluetooth_classic_medium_->GetRemoteDevice(
                                   base::StringPrintf("ReentrantLostAddress_%d",
                                                      lost_count++)));
            std::move(on_device_lost_callback_).Run();
          }};

  ASSERT_TRUE(bluetooth_classic_medium_->StartDiscovery(std::move(callback)));

  NotifyDeviceAdded(kDeviceAddress1, kDeviceName1);
  NotifyDeviceChanged(kDeviceAddress1, kDeviceName2);
  NotifyDeviceRemoved(kDeviceAddress1, kDeviceName2);
  EXPECT_EQ(1, lost_count);

  // Also verify re-entrant GetRemoteDevice() from
  // RemoveStaleBluetoothDevices().
  NotifyDeviceAdded(kDeviceAddress1, kDeviceName1);
  bool stale_lost_called = false;
  on_device_lost_callback_ =
      base::BindOnce([](bool* called) { *called = true; }, &stale_lost_called);
  task_environment_.FastForwardBy(1.5 * kStaleDeviceTimeout);
  EXPECT_TRUE(stale_lost_called);
  EXPECT_EQ(2, lost_count);

  StopDiscovery();
}

TEST_F(BluetoothClassicMediumTest,
       TestDiscovery_StopDiscoveryInsideStaleDeviceLostCallback) {
  int lost_count = 0;
  BluetoothClassicMedium::DiscoveryCallback callback = {
      .device_discovered_cb =
          [this](api::BluetoothDevice& device) {
            std::move(on_device_discovered_callback_).Run();
          },
      .device_lost_cb =
          [this, &lost_count](api::BluetoothDevice& device) {
            ++lost_count;
            // StopDiscovery() resets `discovery_callback_`, destroying this
            // closure; do not access captures after calling it.
            BluetoothClassicMedium* medium = bluetooth_classic_medium_.get();
            EXPECT_TRUE(medium->StopDiscovery());
          }};

  ASSERT_TRUE(bluetooth_classic_medium_->StartDiscovery(std::move(callback)));
  NotifyDeviceAdded(kDeviceAddress1, kDeviceName1);
  NotifyDeviceAdded(kDeviceAddress2, kDeviceName2);

  base::RunLoop session_destroyed_loop;
  fake_adapter_->SetDiscoverySessionDestroyedCallback(
      session_destroyed_loop.QuitClosure());
  task_environment_.FastForwardBy(1.5 * kStaleDeviceTimeout);
  session_destroyed_loop.Run();

  EXPECT_EQ(1, lost_count);
  EXPECT_FALSE(fake_adapter_->IsDiscoverySessionActive());
}

TEST_F(BluetoothClassicMediumTest,
       TestDiscovery_ConcurrentGetRemoteDeviceAndConnectWithAdapterEvents) {
  auto create_callback = []() -> BluetoothClassicMedium::DiscoveryCallback {
    return {
        .device_discovered_cb =
            [](api::BluetoothDevice& device) {
              EXPECT_FALSE(device.GetMacAddress().empty());
              (void)device.GetName();
            },
        .device_name_changed_cb =
            [](api::BluetoothDevice& device) {
              EXPECT_FALSE(device.GetMacAddress().empty());
              (void)device.GetName();
            },
        .device_lost_cb =
            [](api::BluetoothDevice& device) {
              EXPECT_FALSE(device.GetMacAddress().empty());
              (void)device.GetName();
            },
    };
  };

  ASSERT_TRUE(bluetooth_classic_medium_->StartDiscovery(create_callback()));

  bool stop_events = false;
  int event_step = 0;
  base::CancelableRepeatingClosure post_adapter_events;
  post_adapter_events.Reset(base::BindLambdaForTesting([&]() {
    if (stop_events) {
      return;
    }
    switch (event_step % 4) {
      case 0:
        fake_adapter_->NotifyDeviceAdded(
            CreateDeviceInfo(kDeviceAddress1, kLongDeviceName1));
        break;
      case 1:
        fake_adapter_->NotifyDeviceChanged(
            CreateDeviceInfo(kDeviceAddress1, kLongDeviceName2));
        break;
      case 2:
        fake_adapter_->NotifyDeviceChanged(
            CreateDeviceInfo(kDeviceAddress1, kLongDeviceName1));
        break;
      case 3:
        fake_adapter_->NotifyDeviceRemoved(
            CreateDeviceInfo(kDeviceAddress1, kLongDeviceName1));
        break;
    }
    fake_adapter_->NotifyDeviceAdded(
        CreateDeviceInfo(base::StringPrintf("ObserverAddr_%d", event_step % 64),
                         kLongDeviceName1));
    fake_adapter_->NotifyDeviceAdded(CreateDeviceInfo(
        base::StringPrintf("SharedAddr_%d", event_step % 16),
        (event_step % 2 == 0) ? kLongDeviceName1 : kLongDeviceName2));
    ++event_step;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, post_adapter_events.callback());
  }));
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, post_adapter_events.callback());

  // Post the connect worker first so it is scheduled promptly even on
  // constrained worker pools; it mirrors BwuManager calling GetRemoteDevice()
  // and ConnectToService() from a background thread.
  base::RunLoop connect_done_loop;
  base::ThreadPool::PostTaskAndReply(
      FROM_HERE, {base::MayBlock()}, base::BindLambdaForTesting([&]() {
        base::ScopedAllowBaseSyncPrimitivesForTesting allow;
        constexpr int kConnectIterations = 100;
        for (int i = 0; i < kConnectIterations; ++i) {
          BluetoothDevice* device =
              bluetooth_classic_medium_->GetRemoteDevice(kDeviceAddress1);
          ASSERT_NE(device, nullptr);
          EXPECT_EQ(kDeviceAddress1, device->GetMacAddress());
          const std::string name = device->GetName();
          EXPECT_TRUE(name.empty() || name == kLongDeviceName1 ||
                      name == kLongDeviceName2);
          // Connection is intentionally disallowed on `fake_adapter_` so
          // ConnectToService() exercises the sync Mojo call without allocating
          // FakeSocket instances.
          EXPECT_FALSE(bluetooth_classic_medium_->ConnectToService(
              *device, nearby_sharing_service_uuid_.value(),
              /*cancellation_flag=*/nullptr));

          const std::string worker_addr =
              base::StringPrintf("WorkerAddr_%d", i);
          BluetoothDevice* worker_device =
              bluetooth_classic_medium_->GetRemoteDevice(worker_addr);
          ASSERT_NE(worker_device, nullptr);
          EXPECT_EQ(worker_addr, worker_device->GetMacAddress());
        }
      }),
      base::BindLambdaForTesting([&]() {
        stop_events = true;
        post_adapter_events.Cancel();
        connect_done_loop.Quit();
      }));

  // A second worker continuously queries and inserts into the map without
  // blocking on main-thread Mojo IPC so it overlaps directly with
  // AdapterObserver callbacks and StartDiscovery().
  std::atomic<bool> stop_reader{false};
  std::atomic<int> restart_round{0};
  base::RunLoop reader_done_loop;
  base::ThreadPool::PostTaskAndReply(
      FROM_HERE, {base::MayBlock()}, base::BindLambdaForTesting([&]() {
        int slot = 0;
        while (!stop_reader.load(std::memory_order_acquire)) {
          BluetoothDevice* device =
              bluetooth_classic_medium_->GetRemoteDevice(kDeviceAddress1);
          ASSERT_NE(device, nullptr);
          EXPECT_EQ(kDeviceAddress1, device->GetMacAddress());
          const std::string name = device->GetName();
          EXPECT_TRUE(name.empty() || name == kLongDeviceName1 ||
                      name == kLongDeviceName2);
          (void)device->GetLastDiscoveredTime();

          const std::string shared_addr =
              base::StringPrintf("SharedAddr_%d", slot);
          BluetoothDevice* shared =
              bluetooth_classic_medium_->GetRemoteDevice(shared_addr);
          ASSERT_NE(shared, nullptr);
          EXPECT_EQ(shared_addr, shared->GetMacAddress());

          const int round = restart_round.load(std::memory_order_relaxed);
          const std::string reader_addr =
              base::StringPrintf("ReaderAddr_%d_%d", round, slot);
          BluetoothDevice* reader_device =
              bluetooth_classic_medium_->GetRemoteDevice(reader_addr);
          ASSERT_NE(reader_device, nullptr);
          EXPECT_EQ(reader_addr, reader_device->GetMacAddress());

          slot = (slot + 1) % 16;
        }
      }),
      reader_done_loop.QuitClosure());

  connect_done_loop.Run();
  EXPECT_GT(event_step, 0);

  // Also exercise StartDiscovery()'s map iteration concurrently with
  // GetRemoteDevice() insertions from the reader worker.
  bool discovery_active = true;
  for (int round = 1; round <= 5; ++round) {
    StopDiscovery();
    discovery_active = false;
    restart_round.store(round, std::memory_order_relaxed);
    if (!bluetooth_classic_medium_->StartDiscovery(create_callback())) {
      ADD_FAILURE() << "StartDiscovery() failed on round " << round;
      break;
    }
    discovery_active = true;
  }

  stop_reader.store(true, std::memory_order_release);
  reader_done_loop.Run();

  if (discovery_active) {
    StopDiscovery();
  }
}

}  // namespace nearby::chrome
