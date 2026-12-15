// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "device/bluetooth/bluetooth_devices_connect_listener_mac.h"

#import <IOBluetooth/objc/IOBluetoothDevice.h>

#include <memory>

#include "base/barrier_closure.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#import "third_party/ocmock/OCMock/OCMock.h"

// Expose the OS callback so tests can deliver notifications without Bluetooth
// hardware or permission prompts.
@interface BluetoothDevicesConnectListener (Testing)
- (void)deviceConnected:(IOBluetoothUserNotification*)notification
                 device:(IOBluetoothDevice*)device;
@end

namespace device {
namespace {

constexpr char kDeviceAddress[] = "AA:BB:CC:DD:EE:FF";

class MockConnectObserver : public BluetoothDevicesConnectListenerObserver {
 public:
  MOCK_METHOD(void,
              OnConnectNotification,
              (const std::string& device_address),
              (override));
};

class BluetoothDevicesConnectListenerMacTest : public testing::Test {
 public:
  void SetUp() override {
    listener_ = [BluetoothDevicesConnectListener sharedInstance];
    notification_ = OCMStrictClassMock([IOBluetoothUserNotification class]);
    device_ = OCMStrictClassMock([IOBluetoothDevice class]);
    OCMStub([device_ addressString]).andReturn(@"AA:BB:CC:DD:EE:FF");
    OCMStub(
        [device_
            registerForConnectNotifications:listener_
                                   selector:@selector(deviceConnected:device:)])
        .andDo(^(NSInvocation* invocation) {
          ++registration_count_;
          IOBluetoothUserNotification* notification =
              registration_fails_ ? nil : notification_;
          [invocation setReturnValue:&notification];
        });
    OCMStub([notification_ unregister]).andDo(^(NSInvocation*) {
      ++unregistration_count_;
    });
  }

  void TearDown() override {
    [listener_ removeObserver:&observer_];
    [listener_ removeObserver:&other_observer_];
    [device_ stopMocking];
    [notification_ stopMocking];
  }

 protected:
  void Notify() { [listener_ deviceConnected:notification_ device:device_]; }

  void WaitForPostedNotifications() {
    // Notify() posts all deliveries before returning. A following task lets
    // negative assertions observe cancellation without waiting for idle work.
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  base::test::TaskEnvironment task_environment_;
  testing::StrictMock<MockConnectObserver> observer_;
  testing::StrictMock<MockConnectObserver> other_observer_;
  BluetoothDevicesConnectListener* listener_;
  id notification_;
  id device_;
  bool registration_fails_ = false;
  int registration_count_ = 0;
  int unregistration_count_ = 0;
};

TEST_F(BluetoothDevicesConnectListenerMacTest, SharesRegistration) {
  EXPECT_EQ(listener_, [BluetoothDevicesConnectListener sharedInstance]);
  EXPECT_EQ(registration_count_, 0);
  [listener_ addObserver:&observer_];
  [listener_ addObserver:&other_observer_];
  EXPECT_EQ(registration_count_, 1);

  [listener_ removeObserver:&observer_];
  EXPECT_EQ(unregistration_count_, 0);
  [listener_ removeObserver:&other_observer_];
  EXPECT_EQ(unregistration_count_, 1);

  [listener_ addObserver:&observer_];
  EXPECT_EQ(registration_count_, 2);
}

TEST_F(BluetoothDevicesConnectListenerMacTest, BackgroundNotification) {
  [listener_ addObserver:&observer_];
  [listener_ addObserver:&other_observer_];
  auto task_runner = base::SequencedTaskRunner::GetCurrentDefault();
  base::RunLoop run_loop;
  auto notified = base::BarrierClosure(2, run_loop.QuitClosure());
  EXPECT_CALL(observer_, OnConnectNotification(kDeviceAddress))
      .WillOnce([&](const std::string&) {
        EXPECT_TRUE(task_runner->RunsTasksInCurrentSequence());
        notified.Run();
      });
  EXPECT_CALL(other_observer_, OnConnectNotification(kDeviceAddress))
      .WillOnce([&](const std::string&) { notified.Run(); });
  base::ThreadPool::PostTask(FROM_HERE,
                             base::BindLambdaForTesting([&] { Notify(); }));
  run_loop.Run();
}

TEST_F(BluetoothDevicesConnectListenerMacTest,
       RemovalCancelsQueuedNotification) {
  [listener_ addObserver:&observer_];
  [listener_ addObserver:&other_observer_];
  Notify();
  [listener_ removeObserver:&observer_];
  EXPECT_CALL(other_observer_, OnConnectNotification(kDeviceAddress));
  WaitForPostedNotifications();
}

TEST_F(BluetoothDevicesConnectListenerMacTest, DestroyedObserver) {
  auto observer = std::make_unique<testing::StrictMock<MockConnectObserver>>();
  [listener_ addObserver:observer.get()];
  Notify();
  [listener_ removeObserver:observer.get()];
  observer.reset();
  WaitForPostedNotifications();
}

TEST_F(BluetoothDevicesConnectListenerMacTest, LateNotificationAfterRemoval) {
  [listener_ addObserver:&observer_];
  [listener_ removeObserver:&observer_];
  // The OS may still call the process-lifetime receiver after unregistering.
  Notify();
  [listener_ addObserver:&other_observer_];
  WaitForPostedNotifications();

  EXPECT_CALL(other_observer_, OnConnectNotification(kDeviceAddress));
  Notify();
  WaitForPostedNotifications();
}

TEST_F(BluetoothDevicesConnectListenerMacTest,
       ReaddingDoesNotReplayQueuedEvent) {
  [listener_ addObserver:&observer_];
  Notify();
  [listener_ removeObserver:&observer_];
  [listener_ addObserver:&observer_];
  WaitForPostedNotifications();

  EXPECT_CALL(observer_, OnConnectNotification(kDeviceAddress));
  Notify();
  WaitForPostedNotifications();
}

TEST_F(BluetoothDevicesConnectListenerMacTest, CanRemoveDuringNotification) {
  [listener_ addObserver:&observer_];
  EXPECT_CALL(observer_, OnConnectNotification(kDeviceAddress))
      .WillOnce([&](const std::string&) {
        [listener_ removeObserver:&observer_];
        [listener_ addObserver:&other_observer_];
      });
  Notify();
  WaitForPostedNotifications();
  EXPECT_EQ(unregistration_count_, 1);
  EXPECT_EQ(registration_count_, 2);

  EXPECT_CALL(other_observer_, OnConnectNotification(kDeviceAddress));
  Notify();
  WaitForPostedNotifications();
}

TEST_F(BluetoothDevicesConnectListenerMacTest, RegistrationFailure) {
  registration_fails_ = true;
  [listener_ addObserver:&observer_];
  EXPECT_EQ(registration_count_, 1);
  [listener_ removeObserver:&observer_];
  EXPECT_EQ(unregistration_count_, 0);
}

TEST_F(BluetoothDevicesConnectListenerMacTest, RetriesFailedRegistration) {
  registration_fails_ = true;
  [listener_ addObserver:&observer_];
  EXPECT_EQ(registration_count_, 1);

  registration_fails_ = false;
  [listener_ addObserver:&other_observer_];
  EXPECT_EQ(registration_count_, 2);
  EXPECT_CALL(observer_, OnConnectNotification(kDeviceAddress));
  EXPECT_CALL(other_observer_, OnConnectNotification(kDeviceAddress));
  Notify();
  WaitForPostedNotifications();
}

}  // namespace
}  // namespace device
