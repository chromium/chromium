// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/device/usb/usb_device_handle_usbfs.h"

#include <linux/usb/ch9.h>
#include <linux/usbdevice_fs.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/files/scoped_file.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "build/build_config.h"
#include "services/device/public/cpp/device_features.h"
#include "services/device/usb/mock_usb_device.h"
#include "services/device/usb/usb_descriptors.h"
#include "services/device/usb/usb_device.h"
#include "services/device/usb/usb_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace device {

class MockBlockingTaskRunnerHelper
    : public UsbDeviceHandleUsbfs::BlockingTaskRunnerHelper {
 public:
  MockBlockingTaskRunnerHelper() {
    ON_CALL(*this, Initialize)
        .WillByDefault(
            [this](base::ScopedFD fd, base::ScopedFD lifeline_fd,
                   base::WeakPtr<UsbDeviceHandleUsbfs> device_handle,
                   scoped_refptr<base::SequencedTaskRunner> task_runner) {
              device_handle_ = std::move(device_handle);
              task_runner_ = std::move(task_runner);
            });
    ON_CALL(*this, SetConfiguration).WillByDefault(testing::Return(true));
    ON_CALL(*this, ClaimInterface).WillByDefault(testing::Return(true));
    ON_CALL(*this, ReleaseInterface).WillByDefault(testing::Return(true));
    ON_CALL(*this, SetInterface).WillByDefault(testing::Return(true));
    ON_CALL(*this, ResetDevice).WillByDefault(testing::Return(true));
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
    ON_CALL(*this, DetachInterface).WillByDefault(testing::Return(true));
    ON_CALL(*this, ReattachInterface).WillByDefault(testing::Return(true));
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
  }
  ~MockBlockingTaskRunnerHelper() override = default;

  // Simulates OnFileCanWriteWithoutBlocking() posting reaped URBs back to
  // |device_handle_| without requiring a real usbfs file descriptor for
  // FileDescriptorWatcher and ioctl(USBDEVFS_REAPURBNDELAY).
  void NotifyReapedUrbs(const std::vector<usbdevfs_urb*>& urbs) {
    task_runner_->PostTask(FROM_HERE,
                           base::BindOnce(&UsbDeviceHandleUsbfs::ReapedUrbs,
                                          device_handle_, urbs));
  }

  MOCK_METHOD(void,
              Initialize,
              (base::ScopedFD,
               base::ScopedFD,
               base::WeakPtr<UsbDeviceHandleUsbfs>,
               scoped_refptr<base::SequencedTaskRunner>),
              (override));
  MOCK_METHOD(bool, SetConfiguration, (int), (override));
  MOCK_METHOD(bool, ClaimInterface, (int), (override));
  MOCK_METHOD(bool, ReleaseInterface, (int), (override));
  MOCK_METHOD(bool, SetInterface, (int, int), (override));
  MOCK_METHOD(bool, ResetDevice, (), (override));
  MOCK_METHOD(void, DiscardUrb, (UsbDeviceHandleUsbfs::Transfer*), (override));
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
  MOCK_METHOD(bool,
              DetachInterface,
              (int,
               const CombinedInterfaceInfo& interfaceInfo,
               bool allow_unrestricted_detach),
              (override));
  MOCK_METHOD(bool, ReattachInterface, (int), (override));
  MOCK_METHOD(void, ClearDetachedInterfaces, (), (override));
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)

 private:
  base::WeakPtr<UsbDeviceHandleUsbfs> device_handle_;
  scoped_refptr<base::SequencedTaskRunner> task_runner_;
};

class TestUsbDeviceHandleUsbfs : public UsbDeviceHandleUsbfs {
 public:
  TestUsbDeviceHandleUsbfs(
      scoped_refptr<UsbDevice> device,
      scoped_refptr<base::SequencedTaskRunner> blocking_task_runner,
      std::unique_ptr<BlockingTaskRunnerHelper> helper,
      base::OnceClosure on_destroy = base::DoNothing())
      : UsbDeviceHandleUsbfs(std::move(device),
                             /*fd=*/base::ScopedFD(),
                             /*lifeline_fd=*/base::ScopedFD(),
                             /*client_id=*/"",
                             std::move(blocking_task_runner),
                             std::move(helper)),
        on_destroy_(std::move(on_destroy)) {
    ON_CALL(*this, SubmitUrb).WillByDefault(testing::Return(0));
  }

  MOCK_METHOD(int, SubmitUrb, (usbdevfs_urb*), (override));

 protected:
  ~TestUsbDeviceHandleUsbfs() override {
    if (on_destroy_) {
      std::move(on_destroy_).Run();
    }
  }

 private:
  base::OnceClosure on_destroy_;
};

#if BUILDFLAG(IS_ANDROID)
// Simulates UsbDeviceHandleAndroid, which overrides FinishClose() to call
// ReleaseFileDescriptor() instead of closing the file descriptor directly.
class TestAndroidUsbDeviceHandleUsbfs : public TestUsbDeviceHandleUsbfs {
 public:
  TestAndroidUsbDeviceHandleUsbfs(
      scoped_refptr<UsbDevice> device,
      scoped_refptr<base::SequencedTaskRunner> blocking_task_runner,
      std::unique_ptr<BlockingTaskRunnerHelper> helper,
      base::OnceClosure on_destroy,
      base::OnceClosure release_fd_callback)
      : TestUsbDeviceHandleUsbfs(std::move(device),
                                 std::move(blocking_task_runner),
                                 std::move(helper),
                                 std::move(on_destroy)),
        release_fd_callback_(std::move(release_fd_callback)) {}

 protected:
  ~TestAndroidUsbDeviceHandleUsbfs() override = default;

  void FinishClose() override {
    ReleaseFileDescriptor(std::move(release_fd_callback_));
  }

 private:
  base::OnceClosure release_fd_callback_;
};
#endif  // BUILDFLAG(IS_ANDROID)

class UsbDeviceHandleUsbfsTest : public ::testing::Test {
 protected:
  explicit UsbDeviceHandleUsbfsTest(
      const std::vector<base::test::FeatureRef>& disabled_features = {})
      : scoped_feature_list_(
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
            {features::kAutomaticUsbDetach},
#else
            {},
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
            disabled_features),
        usb_device_(base::MakeRefCounted<MockUsbDevice>(/*bus_number=*/0,
                                                        /*port_number=*/0)) {
    mojom::UsbConfigurationInfoPtr config = BuildUsbConfigurationInfoPtr(
        /*configuration_value=*/0, /*self_powered=*/false,
        /*remote_wakeup=*/false, /*maximum_power=*/0);
    mojom::UsbInterfaceInfoPtr interface0 = CreateInterface(0);
    interface0->alternates[0]->endpoints.push_back(BuildUsbEndpointInfoPtr(
        /*address=*/USB_DIR_IN | 1, /*attributes=*/USB_ENDPOINT_XFER_ISOC,
        /*maximum_packet_size=*/64, /*polling_interval=*/1));
    interface0->alternates[0]->endpoints.push_back(BuildUsbEndpointInfoPtr(
        /*address=*/USB_DIR_OUT | 1, /*attributes=*/USB_ENDPOINT_XFER_ISOC,
        /*maximum_packet_size=*/64, /*polling_interval=*/1));
    config->interfaces.push_back(std::move(interface0));
    config->interfaces.push_back(CreateInterface(1));
    config->interfaces.push_back(CreateInterface(2));
    usb_device_->AddMockConfig(std::move(config));
    handle1_ = CreateHandle(usb_device_);
    handle2_ = CreateHandle(usb_device_);
  }
  ~UsbDeviceHandleUsbfsTest() override {
    handle1_->Close();
    handle2_->Close();
  }

  static mojom::UsbInterfaceInfoPtr CreateInterface(int interface_number) {
    return BuildUsbInterfaceInfoPtr(
        interface_number, /*alternate_setting=*/0, /*interface_class=*/0,
        /*interface_subclass=*/0, /*interface_protocol=*/0);
  }

  static scoped_refptr<UsbDeviceHandleUsbfs> CreateHandle(
      scoped_refptr<UsbDevice> usb_device,
      std::unique_ptr<MockBlockingTaskRunnerHelper> helper =
          std::make_unique<MockBlockingTaskRunnerHelper>(),
      scoped_refptr<base::SequencedTaskRunner> blocking_task_runner =
          UsbService::CreateBlockingTaskRunner()) {
    scoped_refptr<UsbDeviceHandleUsbfs> handle =
        base::MakeRefCounted<UsbDeviceHandleUsbfs>(
            usb_device, /*fd=*/base::ScopedFD(),
            /*lifeline_fd=*/base::ScopedFD(),
            /*client_id=*/"", std::move(blocking_task_runner),
            std::move(helper));
    usb_device->handles().push_back(handle.get());
    return handle;
  }

  static scoped_refptr<TestUsbDeviceHandleUsbfs> CreateTestHandle(
      scoped_refptr<UsbDevice> usb_device,
      scoped_refptr<base::SequencedTaskRunner> blocking_task_runner,
      std::unique_ptr<MockBlockingTaskRunnerHelper> helper,
      base::OnceClosure on_destroy = base::DoNothing()) {
    auto handle = base::MakeRefCounted<TestUsbDeviceHandleUsbfs>(
        usb_device, std::move(blocking_task_runner), std::move(helper),
        std::move(on_destroy));
    usb_device->handles().push_back(handle.get());
    return handle;
  }

#if BUILDFLAG(IS_ANDROID)
  static scoped_refptr<TestAndroidUsbDeviceHandleUsbfs> CreateAndroidTestHandle(
      scoped_refptr<UsbDevice> usb_device,
      scoped_refptr<base::SequencedTaskRunner> blocking_task_runner,
      std::unique_ptr<MockBlockingTaskRunnerHelper> helper,
      base::OnceClosure on_destroy,
      base::OnceClosure release_fd_callback) {
    auto handle = base::MakeRefCounted<TestAndroidUsbDeviceHandleUsbfs>(
        usb_device, std::move(blocking_task_runner), std::move(helper),
        std::move(on_destroy), std::move(release_fd_callback));
    usb_device->handles().push_back(handle.get());
    return handle;
  }
#endif  // BUILDFLAG(IS_ANDROID)

  base::test::ScopedFeatureList scoped_feature_list_;
  base::test::TaskEnvironment task_environment_;
  scoped_refptr<MockUsbDevice> usb_device_;
  scoped_refptr<UsbDeviceHandleUsbfs> handle1_;
  scoped_refptr<UsbDeviceHandleUsbfs> handle2_;
};

namespace {

using ::base::test::TestFuture;

TEST_F(UsbDeviceHandleUsbfsTest, ClaimAndRelease) {
  TestFuture<bool> claim_interface_future;
  handle1_->ClaimInterface(1, claim_interface_future.GetCallback());
  ASSERT_TRUE(claim_interface_future.Get());

  TestFuture<bool> release_interface_future;
  handle1_->ReleaseInterface(1, release_interface_future.GetCallback());
  ASSERT_TRUE(release_interface_future.Get());
}

TEST_F(UsbDeviceHandleUsbfsTest, ReleaseWrongInterface) {
  TestFuture<bool> claim_interface_future;
  handle1_->ClaimInterface(1, claim_interface_future.GetCallback());
  ASSERT_TRUE(claim_interface_future.Get());

  TestFuture<bool> release_interface_future;
  handle1_->ReleaseInterface(2, release_interface_future.GetCallback());
  ASSERT_FALSE(release_interface_future.Get());
}

TEST_F(UsbDeviceHandleUsbfsTest, ClaimSameInterfaceConcurrently) {
  TestFuture<bool> claim_interface_future1;
  handle1_->ClaimInterface(1, claim_interface_future1.GetCallback());
  ASSERT_TRUE(claim_interface_future1.Get());

  TestFuture<bool> claim_interface_future2;
  handle2_->ClaimInterface(1, claim_interface_future2.GetCallback());
  ASSERT_FALSE(claim_interface_future2.Get());

  TestFuture<bool> release_interface_future1;
  handle2_->ReleaseInterface(1, release_interface_future1.GetCallback());
  ASSERT_FALSE(release_interface_future1.Get());

  TestFuture<bool> release_interface_future2;
  handle1_->ReleaseInterface(1, release_interface_future2.GetCallback());
  ASSERT_TRUE(release_interface_future2.Get());

  TestFuture<bool> claim_interface_future3;
  handle2_->ClaimInterface(1, claim_interface_future3.GetCallback());
  ASSERT_TRUE(claim_interface_future3.Get());

  TestFuture<bool> release_interface_future3;
  handle2_->ReleaseInterface(1, release_interface_future3.GetCallback());
  ASSERT_TRUE(release_interface_future3.Get());
}

TEST_F(UsbDeviceHandleUsbfsTest, ClaimDifferentInterfacesConcurrently) {
  TestFuture<bool> claim_interface_future1;
  handle1_->ClaimInterface(1, claim_interface_future1.GetCallback());
  ASSERT_TRUE(claim_interface_future1.Get());

  TestFuture<bool> claim_interface_future2;
  handle2_->ClaimInterface(2, claim_interface_future2.GetCallback());
  ASSERT_TRUE(claim_interface_future2.Get());

  TestFuture<bool> release_interface_future1;
  handle2_->ReleaseInterface(2, release_interface_future1.GetCallback());
  ASSERT_TRUE(release_interface_future1.Get());

  TestFuture<bool> release_interface_future2;
  handle1_->ReleaseInterface(1, release_interface_future2.GetCallback());
  ASSERT_TRUE(release_interface_future2.Get());
}

TEST_F(UsbDeviceHandleUsbfsTest, ClaimSameInterfaceSequentially) {
  TestFuture<bool> claim_interface_future1;
  handle1_->ClaimInterface(1, claim_interface_future1.GetCallback());
  ASSERT_TRUE(claim_interface_future1.Get());

  TestFuture<bool> release_interface_future1;
  handle1_->ReleaseInterface(1, release_interface_future1.GetCallback());
  ASSERT_TRUE(release_interface_future1.Get());

  TestFuture<bool> claim_interface_future2;
  handle2_->ClaimInterface(1, claim_interface_future2.GetCallback());
  ASSERT_TRUE(claim_interface_future2.Get());

  TestFuture<bool> release_interface_future2;
  handle2_->ReleaseInterface(1, release_interface_future2.GetCallback());
  ASSERT_TRUE(release_interface_future2.Get());
}

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
TEST_F(UsbDeviceHandleUsbfsTest, ClaimForwardsAllowUnrestrictedDetach) {
  auto helper1 = std::make_unique<MockBlockingTaskRunnerHelper>();
  EXPECT_CALL(*helper1,
              DetachInterface(1, testing::_, /*allow_unrestricted_detach=*/false))
      .WillOnce(testing::Return(true));
  scoped_refptr<UsbDeviceHandleUsbfs> restricted_handle =
      CreateHandle(usb_device_, std::move(helper1));

  TestFuture<bool> claim_restricted_future;
  restricted_handle->ClaimInterface(1, claim_restricted_future.GetCallback());
  ASSERT_TRUE(claim_restricted_future.Get());
  restricted_handle->Close();

  auto helper2 = std::make_unique<MockBlockingTaskRunnerHelper>();
  EXPECT_CALL(*helper2,
              DetachInterface(2, testing::_, /*allow_unrestricted_detach=*/true))
      .WillOnce(testing::Return(true));
  scoped_refptr<UsbDeviceHandleUsbfs> unrestricted_handle =
      CreateHandle(usb_device_, std::move(helper2));
  unrestricted_handle->set_allow_unrestricted_detach(true);

  TestFuture<bool> claim_unrestricted_future;
  unrestricted_handle->ClaimInterface(
      2, claim_unrestricted_future.GetCallback());
  ASSERT_TRUE(claim_unrestricted_future.Get());
  unrestricted_handle->Close();
}
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)

TEST_F(UsbDeviceHandleUsbfsTest, SetInterfaceAlternateSettingUnclaimed) {
  TestFuture<bool> set_interface_future;
  handle1_->SetInterfaceAlternateSetting(1, 0,
                                         set_interface_future.GetCallback());
  ASSERT_FALSE(set_interface_future.Get());

  TestFuture<bool> claim_interface_future;
  handle1_->ClaimInterface(1, claim_interface_future.GetCallback());
  ASSERT_TRUE(claim_interface_future.Get());

  TestFuture<bool> set_interface_future2;
  handle1_->SetInterfaceAlternateSetting(1, 0,
                                         set_interface_future2.GetCallback());
  ASSERT_TRUE(set_interface_future2.Get());
}

// Regression test for crbug.com/580840741: after USBDEVFS_RESET unbinds usbfs
// in the kernel, a subsequent SetConfiguration() can succeed. Stale interface
// claims must be cleared instead of rebound into the new configuration.
TEST_F(UsbDeviceHandleUsbfsTest, SetConfigurationAfterResetClearsStaleClaims) {
  mojom::UsbConfigurationInfoPtr config1 = BuildUsbConfigurationInfoPtr(
      /*configuration_value=*/1, /*self_powered=*/false,
      /*remote_wakeup=*/false, /*maximum_power=*/0);
  mojom::UsbInterfaceInfoPtr iface1 = BuildUsbInterfaceInfoPtr(
      /*interface_number=*/0, /*alternate_setting=*/0,
      /*interface_class=*/0xFF, /*interface_subclass=*/0,
      /*interface_protocol=*/0);
  iface1->alternates[0]->endpoints.push_back(BuildUsbEndpointInfoPtr(
      /*address=*/0x81, /*attributes=*/0x02, /*maximum_packet_size=*/64,
      /*polling_interval=*/0));
  config1->interfaces.push_back(std::move(iface1));
  usb_device_->AddMockConfig(std::move(config1));

  mojom::UsbConfigurationInfoPtr config2 = BuildUsbConfigurationInfoPtr(
      /*configuration_value=*/2, /*self_powered=*/false,
      /*remote_wakeup=*/false, /*maximum_power=*/0);
  mojom::UsbInterfaceInfoPtr iface2 = BuildUsbInterfaceInfoPtr(
      /*interface_number=*/0, /*alternate_setting=*/0,
      /*interface_class=*/0x0B, /*interface_subclass=*/0,
      /*interface_protocol=*/0);
  iface2->alternates[0]->endpoints.push_back(BuildUsbEndpointInfoPtr(
      /*address=*/0x81, /*attributes=*/0x02, /*maximum_packet_size=*/64,
      /*polling_interval=*/0));
  iface2->alternates[0]->endpoints.push_back(BuildUsbEndpointInfoPtr(
      /*address=*/0x82, /*attributes=*/0x03, /*maximum_packet_size=*/8,
      /*polling_interval=*/1));
  config2->interfaces.push_back(std::move(iface2));
  usb_device_->AddMockConfig(std::move(config2));

  usb_device_->ActiveConfigurationChanged(1);

  TestFuture<bool> claim_future;
  handle1_->ClaimInterface(0, claim_future.GetCallback());
  ASSERT_TRUE(claim_future.Get());
  ASSERT_NE(handle1_->FindInterfaceByEndpoint(0x81), nullptr);

  // Resetting preserves config 1 in Chromium (matching usb_reset_device()).
  TestFuture<bool> reset_future;
  handle1_->ResetDevice(reset_future.GetCallback());
  ASSERT_TRUE(reset_future.Get());
  EXPECT_EQ(usb_device_->device_info().active_configuration, 1);

  // Switching to configuration 2 clears stale claims and endpoints rather than
  // rebinding interface 0 to the Smart Card (0x0B) interface.
  TestFuture<bool> set_config_future;
  handle1_->SetConfiguration(2, set_config_future.GetCallback());
  ASSERT_TRUE(set_config_future.Get());
  EXPECT_EQ(usb_device_->device_info().active_configuration, 2);
  EXPECT_EQ(handle1_->FindInterfaceByEndpoint(0x81), nullptr);
  EXPECT_EQ(handle1_->FindInterfaceByEndpoint(0x82), nullptr);

  TestFuture<bool> set_alt_future;
  handle1_->SetInterfaceAlternateSetting(0, 0, set_alt_future.GetCallback());
  EXPECT_FALSE(set_alt_future.Get());

  TestFuture<mojom::UsbTransferStatus, scoped_refptr<base::RefCountedBytes>,
             size_t>
      transfer_future;
  auto buffer = base::MakeRefCounted<base::RefCountedBytes>(64);
  handle1_->GenericTransfer(mojom::UsbTransferDirection::INBOUND,
                            /*endpoint_number=*/1, std::move(buffer),
                            /*timeout=*/0, transfer_future.GetCallback());
  EXPECT_EQ(transfer_future.Get<0>(), mojom::UsbTransferStatus::TRANSFER_ERROR);
}

// Verify `SetConfiguration()` on one handle clears stale claims, endpoint maps,
// and detached interface records across all open handles on the same
// `UsbDevice` (crbug.com/580840741).
TEST_F(UsbDeviceHandleUsbfsTest, SetConfigurationClearsClaimsAcrossAllHandles) {
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
  TestFuture<void> sibling_detached_cleared;
  auto main_task_runner = base::SequencedTaskRunner::GetCurrentDefault();
  auto sibling_helper = std::make_unique<MockBlockingTaskRunnerHelper>();
  EXPECT_CALL(*sibling_helper, ClearDetachedInterfaces())
      .WillOnce([main_task_runner,
                 cb = sibling_detached_cleared.GetCallback()]() mutable {
        main_task_runner->PostTask(FROM_HERE, std::move(cb));
      });
  scoped_refptr<UsbDeviceHandleUsbfs> sibling_handle =
      CreateHandle(usb_device_, std::move(sibling_helper));
  base::ScopedClosureRunner close_sibling(
      base::BindOnce(&UsbDeviceHandleUsbfs::Close, sibling_handle));
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)

  mojom::UsbConfigurationInfoPtr config1 = BuildUsbConfigurationInfoPtr(
      /*configuration_value=*/1, /*self_powered=*/false,
      /*remote_wakeup=*/false, /*maximum_power=*/0);
  mojom::UsbInterfaceInfoPtr iface1 = BuildUsbInterfaceInfoPtr(
      /*interface_number=*/0, /*alternate_setting=*/0,
      /*interface_class=*/0xFF, /*interface_subclass=*/0,
      /*interface_protocol=*/0);
  iface1->alternates[0]->endpoints.push_back(BuildUsbEndpointInfoPtr(
      /*address=*/0x81, /*attributes=*/0x02, /*maximum_packet_size=*/64,
      /*polling_interval=*/0));
  config1->interfaces.push_back(std::move(iface1));
  usb_device_->AddMockConfig(std::move(config1));

  mojom::UsbConfigurationInfoPtr config2 = BuildUsbConfigurationInfoPtr(
      /*configuration_value=*/2, /*self_powered=*/false,
      /*remote_wakeup=*/false, /*maximum_power=*/0);
  mojom::UsbInterfaceInfoPtr iface2 = BuildUsbInterfaceInfoPtr(
      /*interface_number=*/0, /*alternate_setting=*/0,
      /*interface_class=*/0x0B, /*interface_subclass=*/0,
      /*interface_protocol=*/0);
  iface2->alternates[0]->endpoints.push_back(BuildUsbEndpointInfoPtr(
      /*address=*/0x81, /*attributes=*/0x02, /*maximum_packet_size=*/64,
      /*polling_interval=*/0));
  config2->interfaces.push_back(std::move(iface2));
  usb_device_->AddMockConfig(std::move(config2));

  usb_device_->ActiveConfigurationChanged(1);

  TestFuture<bool> claim_future;
  handle1_->ClaimInterface(0, claim_future.GetCallback());
  ASSERT_TRUE(claim_future.Get());
  ASSERT_NE(handle1_->FindInterfaceByEndpoint(0x81), nullptr);

  TestFuture<bool> reset_future;
  handle2_->ResetDevice(reset_future.GetCallback());
  ASSERT_TRUE(reset_future.Get());

  TestFuture<bool> set_config_future;
  handle2_->SetConfiguration(2, set_config_future.GetCallback());
  ASSERT_TRUE(set_config_future.Get());
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
  EXPECT_TRUE(sibling_detached_cleared.Wait());
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)

  EXPECT_EQ(handle1_->FindInterfaceByEndpoint(0x81), nullptr);
  TestFuture<bool> set_alt_future;
  handle1_->SetInterfaceAlternateSetting(0, 0, set_alt_future.GetCallback());
  EXPECT_FALSE(set_alt_future.Get());
}

// Verify switching to a configuration that lacks a previously claimed interface
// clears stale claims instead of crashing (crbug.com/580840741).
TEST_F(UsbDeviceHandleUsbfsTest,
       SetConfigurationToMissingInterfaceDoesNotCrash) {
  mojom::UsbConfigurationInfoPtr config1 = BuildUsbConfigurationInfoPtr(
      /*configuration_value=*/1, /*self_powered=*/false,
      /*remote_wakeup=*/false, /*maximum_power=*/0);
  mojom::UsbInterfaceInfoPtr iface0 = BuildUsbInterfaceInfoPtr(
      /*interface_number=*/0, /*alternate_setting=*/0,
      /*interface_class=*/0xFF, /*interface_subclass=*/0,
      /*interface_protocol=*/0);
  iface0->alternates[0]->endpoints.push_back(BuildUsbEndpointInfoPtr(
      /*address=*/0x81, /*attributes=*/0x02, /*maximum_packet_size=*/64,
      /*polling_interval=*/0));
  config1->interfaces.push_back(std::move(iface0));
  usb_device_->AddMockConfig(std::move(config1));

  mojom::UsbConfigurationInfoPtr config2 = BuildUsbConfigurationInfoPtr(
      /*configuration_value=*/2, /*self_powered=*/false,
      /*remote_wakeup=*/false, /*maximum_power=*/0);
  config2->interfaces.push_back(CreateInterface(1));
  usb_device_->AddMockConfig(std::move(config2));

  usb_device_->ActiveConfigurationChanged(1);

  TestFuture<bool> claim_future;
  handle1_->ClaimInterface(0, claim_future.GetCallback());
  ASSERT_TRUE(claim_future.Get());

  TestFuture<bool> reset_future;
  handle1_->ResetDevice(reset_future.GetCallback());
  ASSERT_TRUE(reset_future.Get());

  TestFuture<bool> set_config_future;
  handle1_->SetConfiguration(2, set_config_future.GetCallback());
  ASSERT_TRUE(set_config_future.Get());
  EXPECT_EQ(handle1_->FindInterfaceByEndpoint(0x81), nullptr);
}

// Verify a failed SetConfiguration() (e.g., kernel -EBUSY) preserves existing
// active configuration and claimed interface state.
TEST_F(UsbDeviceHandleUsbfsTest, SetConfigurationFailurePreservesClaims) {
  auto helper = std::make_unique<MockBlockingTaskRunnerHelper>();
  ON_CALL(*helper, SetConfiguration).WillByDefault(testing::Return(false));
  scoped_refptr<UsbDeviceHandleUsbfs> handle =
      CreateHandle(usb_device_, std::move(helper));

  mojom::UsbConfigurationInfoPtr config1 = BuildUsbConfigurationInfoPtr(
      /*configuration_value=*/1, /*self_powered=*/false,
      /*remote_wakeup=*/false, /*maximum_power=*/0);
  mojom::UsbInterfaceInfoPtr iface0 = BuildUsbInterfaceInfoPtr(
      /*interface_number=*/0, /*alternate_setting=*/0,
      /*interface_class=*/0xFF, /*interface_subclass=*/0,
      /*interface_protocol=*/0);
  iface0->alternates[0]->endpoints.push_back(BuildUsbEndpointInfoPtr(
      /*address=*/0x81, /*attributes=*/0x02, /*maximum_packet_size=*/64,
      /*polling_interval=*/0));
  config1->interfaces.push_back(std::move(iface0));
  usb_device_->AddMockConfig(std::move(config1));

  usb_device_->ActiveConfigurationChanged(1);

  TestFuture<bool> claim_future;
  handle->ClaimInterface(0, claim_future.GetCallback());
  ASSERT_TRUE(claim_future.Get());
  ASSERT_NE(handle->FindInterfaceByEndpoint(0x81), nullptr);

  TestFuture<bool> set_config_future;
  handle->SetConfiguration(2, set_config_future.GetCallback());
  ASSERT_FALSE(set_config_future.Get());
  EXPECT_EQ(usb_device_->device_info().active_configuration, 1);
  EXPECT_NE(handle->FindInterfaceByEndpoint(0x81), nullptr);

  handle->Close();
}

// Verify ReleaseInterface() completing after a sibling handle's
// SetConfiguration() cleared interfaces_ does not crash or reattach a driver on
// the new configuration.
TEST_F(UsbDeviceHandleUsbfsTest,
       ReleaseInterfaceCompletingAfterSetConfigurationDoesNotCrash) {
  scoped_refptr<base::SequencedTaskRunner> blocking_task_runner =
      UsbService::CreateBlockingTaskRunner();
  auto helper = std::make_unique<MockBlockingTaskRunnerHelper>();
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
  EXPECT_CALL(*helper, ReattachInterface).Times(0);
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
  scoped_refptr<UsbDeviceHandleUsbfs> handle =
      CreateHandle(usb_device_, std::move(helper), blocking_task_runner);

  mojom::UsbConfigurationInfoPtr config1 = BuildUsbConfigurationInfoPtr(
      /*configuration_value=*/1, /*self_powered=*/false,
      /*remote_wakeup=*/false, /*maximum_power=*/0);
  config1->interfaces.push_back(CreateInterface(0));
  usb_device_->AddMockConfig(std::move(config1));

  mojom::UsbConfigurationInfoPtr config2 = BuildUsbConfigurationInfoPtr(
      /*configuration_value=*/2, /*self_powered=*/false,
      /*remote_wakeup=*/false, /*maximum_power=*/0);
  config2->interfaces.push_back(CreateInterface(0));
  usb_device_->AddMockConfig(std::move(config2));

  usb_device_->ActiveConfigurationChanged(1);

  TestFuture<bool> claim_future;
  handle->ClaimInterface(0, claim_future.GetCallback());
  ASSERT_TRUE(claim_future.Get());

  // Hold `handle`'s blocking sequence so `handle2_->SetConfiguration(2)`
  // completes before `ReleaseInterfaceComplete()` runs on the main sequence.
  base::WaitableEvent unblock_release;
  blocking_task_runner->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&unblock_release]() {
        base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
        unblock_release.Wait();
      }));

  TestFuture<bool> release_future;
  handle->ReleaseInterface(0, release_future.GetCallback());

  TestFuture<bool> set_config_future;
  handle2_->SetConfiguration(2, set_config_future.GetCallback());
  const bool set_config_succeeded = set_config_future.Get();
  unblock_release.Signal();
  EXPECT_TRUE(set_config_succeeded);
  EXPECT_TRUE(release_future.Get());

  handle->Close();
}

// Verify closing the initiating handle while SetConfiguration() is queued on
// its FIFO blocking sequence still updates active_configuration and clears
// stale claims across remaining open handles (crbug.com/580840741).
TEST_F(UsbDeviceHandleUsbfsTest,
       SetConfigurationFollowedByCloseUpdatesDeviceAndClearsOtherHandles) {
  scoped_refptr<base::SequencedTaskRunner> blocking_task_runner =
      UsbService::CreateBlockingTaskRunner();
  scoped_refptr<UsbDeviceHandleUsbfs> closing_handle = CreateHandle(
      usb_device_, std::make_unique<MockBlockingTaskRunnerHelper>(),
      blocking_task_runner);

  mojom::UsbConfigurationInfoPtr config1 = BuildUsbConfigurationInfoPtr(
      /*configuration_value=*/1, /*self_powered=*/false,
      /*remote_wakeup=*/false, /*maximum_power=*/0);
  mojom::UsbInterfaceInfoPtr iface1 = BuildUsbInterfaceInfoPtr(
      /*interface_number=*/0, /*alternate_setting=*/0,
      /*interface_class=*/0xFF, /*interface_subclass=*/0,
      /*interface_protocol=*/0);
  iface1->alternates[0]->endpoints.push_back(BuildUsbEndpointInfoPtr(
      /*address=*/0x81, /*attributes=*/0x02, /*maximum_packet_size=*/64,
      /*polling_interval=*/0));
  config1->interfaces.push_back(std::move(iface1));
  usb_device_->AddMockConfig(std::move(config1));

  mojom::UsbConfigurationInfoPtr config2 = BuildUsbConfigurationInfoPtr(
      /*configuration_value=*/2, /*self_powered=*/false,
      /*remote_wakeup=*/false, /*maximum_power=*/0);
  mojom::UsbInterfaceInfoPtr iface2 = BuildUsbInterfaceInfoPtr(
      /*interface_number=*/0, /*alternate_setting=*/0,
      /*interface_class=*/0x0B, /*interface_subclass=*/0,
      /*interface_protocol=*/0);
  iface2->alternates[0]->endpoints.push_back(BuildUsbEndpointInfoPtr(
      /*address=*/0x81, /*attributes=*/0x02, /*maximum_packet_size=*/64,
      /*polling_interval=*/0));
  config2->interfaces.push_back(std::move(iface2));
  usb_device_->AddMockConfig(std::move(config2));

  usb_device_->ActiveConfigurationChanged(1);

  TestFuture<bool> claim_future;
  handle1_->ClaimInterface(0, claim_future.GetCallback());
  ASSERT_TRUE(claim_future.Get());
  ASSERT_NE(handle1_->FindInterfaceByEndpoint(0x81), nullptr);

  TestFuture<bool> reset_future;
  closing_handle->ResetDevice(reset_future.GetCallback());
  ASSERT_TRUE(reset_future.Get());

  // Hold `closing_handle`'s blocking sequence so `Close()` runs before
  // `SetConfiguration(2)` completes on the blocking sequence.
  base::WaitableEvent unblock_set_config;
  blocking_task_runner->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&unblock_set_config]() {
        base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
        unblock_set_config.Wait();
      }));

  TestFuture<bool> set_config_future;
  closing_handle->SetConfiguration(2, set_config_future.GetCallback());
  closing_handle->Close();
  closing_handle.reset();

  unblock_set_config.Signal();
  ASSERT_TRUE(set_config_future.Get());

  EXPECT_EQ(usb_device_->device_info().active_configuration, 2);
  EXPECT_EQ(handle1_->FindInterfaceByEndpoint(0x81), nullptr);
  TestFuture<bool> set_alt_future;
  handle1_->SetInterfaceAlternateSetting(0, 0, set_alt_future.GetCallback());
  EXPECT_FALSE(set_alt_future.Get());
}

class UsbDeviceHandleUsbfsClearClaimsDisabledTest
    : public UsbDeviceHandleUsbfsTest {
 protected:
  UsbDeviceHandleUsbfsClearClaimsDisabledTest()
      : UsbDeviceHandleUsbfsTest(/*disabled_features=*/{
            features::kWebUsbClearClaimsOnSetConfiguration}) {}
};

// Verify disabling the kWebUsbClearClaimsOnSetConfiguration kill switch
// restores legacy RefreshEndpointInfo() behavior while keeping the
// !interface.IsValid() crash guard active.
TEST_F(UsbDeviceHandleUsbfsClearClaimsDisabledTest,
       SetConfigurationKillSwitchDisabledRefreshesWithoutCrashing) {
  mojom::UsbConfigurationInfoPtr config1 = BuildUsbConfigurationInfoPtr(
      /*configuration_value=*/1, /*self_powered=*/false,
      /*remote_wakeup=*/false, /*maximum_power=*/0);
  mojom::UsbInterfaceInfoPtr iface1 = BuildUsbInterfaceInfoPtr(
      /*interface_number=*/0, /*alternate_setting=*/0,
      /*interface_class=*/0xFF, /*interface_subclass=*/0,
      /*interface_protocol=*/0);
  iface1->alternates[0]->endpoints.push_back(BuildUsbEndpointInfoPtr(
      /*address=*/0x81, /*attributes=*/0x02, /*maximum_packet_size=*/64,
      /*polling_interval=*/0));
  config1->interfaces.push_back(std::move(iface1));
  usb_device_->AddMockConfig(std::move(config1));

  mojom::UsbConfigurationInfoPtr config2 = BuildUsbConfigurationInfoPtr(
      /*configuration_value=*/2, /*self_powered=*/false,
      /*remote_wakeup=*/false, /*maximum_power=*/0);
  mojom::UsbInterfaceInfoPtr iface2 = BuildUsbInterfaceInfoPtr(
      /*interface_number=*/0, /*alternate_setting=*/0,
      /*interface_class=*/0x0B, /*interface_subclass=*/0,
      /*interface_protocol=*/0);
  iface2->alternates[0]->endpoints.push_back(BuildUsbEndpointInfoPtr(
      /*address=*/0x81, /*attributes=*/0x02, /*maximum_packet_size=*/64,
      /*polling_interval=*/0));
  config2->interfaces.push_back(std::move(iface2));
  usb_device_->AddMockConfig(std::move(config2));

  mojom::UsbConfigurationInfoPtr config3 = BuildUsbConfigurationInfoPtr(
      /*configuration_value=*/3, /*self_powered=*/false,
      /*remote_wakeup=*/false, /*maximum_power=*/0);
  config3->interfaces.push_back(CreateInterface(1));
  usb_device_->AddMockConfig(std::move(config3));

  usb_device_->ActiveConfigurationChanged(1);

  TestFuture<bool> claim_future;
  handle1_->ClaimInterface(0, claim_future.GetCallback());
  ASSERT_TRUE(claim_future.Get());

  TestFuture<bool> reset_future;
  handle1_->ResetDevice(reset_future.GetCallback());
  ASSERT_TRUE(reset_future.Get());

  // Legacy path rebinds interface 0 in config 2.
  TestFuture<bool> set_config2_future;
  handle1_->SetConfiguration(2, set_config2_future.GetCallback());
  ASSERT_TRUE(set_config2_future.Get());
  EXPECT_NE(handle1_->FindInterfaceByEndpoint(0x81), nullptr);

  // Missing interface 0 in config 3 still does not crash RefreshEndpointInfo().
  TestFuture<bool> set_config3_future;
  handle1_->SetConfiguration(3, set_config3_future.GetCallback());
  ASSERT_TRUE(set_config3_future.Get());
  EXPECT_EQ(handle1_->FindInterfaceByEndpoint(0x81), nullptr);
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
TEST_F(UsbDeviceHandleUsbfsTest, CloseWithUnreapedTimedOutTransfers) {
  scoped_refptr<base::SequencedTaskRunner> blocking_task_runner =
      UsbService::CreateBlockingTaskRunner();
  auto helper =
      std::make_unique<testing::NiceMock<MockBlockingTaskRunnerHelper>>();
  MockBlockingTaskRunnerHelper* helper_ptr = helper.get();

  TestFuture<void> destroyed_future;
  auto handle =
      CreateTestHandle(usb_device_, blocking_task_runner, std::move(helper),
                       destroyed_future.GetCallback());

  usbdevfs_urb* urb1 = nullptr;
  usbdevfs_urb* urb2 = nullptr;
  EXPECT_CALL(*handle, SubmitUrb)
      .WillOnce([&urb1](usbdevfs_urb* urb) {
        urb1 = urb;
        return 0;
      })
      .WillOnce([&urb2](usbdevfs_urb* urb) {
        urb2 = urb;
        return 0;
      });

  using TransferResultFuture =
      TestFuture<mojom::UsbTransferStatus, scoped_refptr<base::RefCountedBytes>,
                 size_t>;

  TransferResultFuture transfer_future1;
  auto buffer1 = base::MakeRefCounted<base::RefCountedBytes>(
      std::vector<uint8_t>{1, 2, 3, 4});
  handle->ControlTransfer(mojom::UsbTransferDirection::INBOUND,
                          mojom::UsbControlTransferType::STANDARD,
                          mojom::UsbControlTransferRecipient::DEVICE,
                          /*request=*/0, /*value=*/0, /*index=*/0,
                          std::move(buffer1),
                          /*timeout=*/1, transfer_future1.GetCallback());

  TransferResultFuture transfer_future2;
  auto buffer2 = base::MakeRefCounted<base::RefCountedBytes>(
      std::vector<uint8_t>{5, 6, 7, 8});
  handle->ControlTransfer(mojom::UsbTransferDirection::OUTBOUND,
                          mojom::UsbControlTransferType::STANDARD,
                          mojom::UsbControlTransferRecipient::DEVICE,
                          /*request=*/0, /*value=*/0, /*index=*/0,
                          std::move(buffer2),
                          /*timeout=*/1, transfer_future2.GetCallback());

  ASSERT_NE(urb1, nullptr);
  ASSERT_NE(urb2, nullptr);

  // Wait for both transfers to time out.
  EXPECT_EQ(transfer_future1.Get<0>(), mojom::UsbTransferStatus::TIMEOUT);
  EXPECT_EQ(transfer_future2.Get<0>(), mojom::UsbTransferStatus::TIMEOUT);

  // Flush the blocking task runner and main sequence so that DiscardUrb() and
  // UrbDiscarded() have completed and released their references to |handle|.
  TestFuture<void> discard_flushed;
  blocking_task_runner->PostTaskAndReply(FROM_HERE, base::DoNothing(),
                                         discard_flushed.GetCallback());
  ASSERT_TRUE(discard_flushed.Wait());

  // Queue a task on the blocking task runner that simulates the kernel/reaper
  // accessing the URBs right before
  // BlockingTaskRunnerHelper::CloseFileDescriptor() runs:
  // - |urb1| is reaped before CloseFileDescriptor() runs (cleaned up by
  //   ReapedUrbs()).
  // - |urb2| remains un-reaped when CloseFileDescriptor() runs (cleaned up by
  //   FinishCloseComplete()).
  base::WaitableEvent close_called_event;
  blocking_task_runner->PostTask(
      FROM_HERE, base::BindLambdaForTesting(
                     [&close_called_event, helper_ptr, urb1, urb2]() {
                       base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
                       close_called_event.Wait();

                       urb1->status = -ENOENT;
                       urb1->actual_length = 0;

                       urb2->status = -ENOENT;
                       urb2->actual_length = 0;

                       helper_ptr->NotifyReapedUrbs({urb1});
                     }));

  // Close the handle and drop the caller's last reference while the URBs are
  // still pending on the blocking task runner.
  handle->Close();
  handle.reset();

  // The handle and its transfers must remain alive until
  // BlockingTaskRunnerHelper::CloseFileDescriptor() and FinishCloseComplete()
  // have run.
  EXPECT_FALSE(destroyed_future.IsReady());

  close_called_event.Signal();
  ASSERT_TRUE(destroyed_future.Wait());
}

TEST_F(UsbDeviceHandleUsbfsTest, CloseCalledReentrantlyFromTransferCallback) {
  scoped_refptr<base::SequencedTaskRunner> blocking_task_runner =
      UsbService::CreateBlockingTaskRunner();
  auto helper =
      std::make_unique<testing::NiceMock<MockBlockingTaskRunnerHelper>>();

  TestFuture<void> destroyed_future;
  auto handle =
      CreateTestHandle(usb_device_, blocking_task_runner, std::move(helper),
                       destroyed_future.GetCallback());

  TestFuture<mojom::UsbTransferStatus> status_future;
  auto buffer = base::MakeRefCounted<base::RefCountedBytes>(
      std::vector<uint8_t>{1, 2, 3, 4});
  handle->ControlTransfer(mojom::UsbTransferDirection::INBOUND,
                          mojom::UsbControlTransferType::STANDARD,
                          mojom::UsbControlTransferRecipient::DEVICE,
                          /*request=*/0, /*value=*/0, /*index=*/0,
                          std::move(buffer),
                          /*timeout=*/0,
                          base::BindLambdaForTesting(
                              [&](mojom::UsbTransferStatus status,
                                  scoped_refptr<base::RefCountedBytes> buffer,
                                  size_t bytes_transferred) {
                                handle->Close();
                                status_future.SetValue(status);
                              }));

  handle->Close();
  handle.reset();

  EXPECT_EQ(status_future.Get(), mojom::UsbTransferStatus::CANCELLED);
  ASSERT_TRUE(destroyed_future.Wait());
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

// Verifies that completing an isochronous IN transfer with trailing
// `usbdevfs_iso_packet_desc` entries frees `Transfer` without a PartitionAlloc
// sized-deallocation bucket mismatch (crbug.com/600188541).
TEST_F(UsbDeviceHandleUsbfsTest, IsochronousTransferInCompletes) {
  scoped_refptr<base::SequencedTaskRunner> blocking_task_runner =
      UsbService::CreateBlockingTaskRunner();
  auto helper =
      std::make_unique<testing::NiceMock<MockBlockingTaskRunnerHelper>>();
  MockBlockingTaskRunnerHelper* helper_ptr = helper.get();

  TestFuture<void> destroyed_future;
  auto handle =
      CreateTestHandle(usb_device_, blocking_task_runner, std::move(helper),
                       destroyed_future.GetCallback());

  TestFuture<bool> claim_future;
  handle->ClaimInterface(0, claim_future.GetCallback());
  ASSERT_TRUE(claim_future.Get());

  // Use 32 packets so `sizeof(Transfer) + kNumPackets *
  // sizeof(usbdevfs_iso_packet_desc)` crosses a PartitionAlloc bucket boundary.
  constexpr size_t kNumPackets = 32;
  constexpr uint32_t kPacketLength = 64;
  std::vector<uint32_t> packet_lengths(kNumPackets, kPacketLength);

  usbdevfs_urb* submitted_urb = nullptr;
  EXPECT_CALL(*handle, SubmitUrb).WillOnce([&submitted_urb](usbdevfs_urb* urb) {
    submitted_urb = urb;
    return 0;
  });

  TestFuture<scoped_refptr<base::RefCountedBytes>,
             std::vector<mojom::UsbIsochronousPacketPtr>>
      transfer_future;
  handle->IsochronousTransferIn(/*endpoint_number=*/1, packet_lengths,
                                /*timeout=*/0, transfer_future.GetCallback());

  ASSERT_NE(submitted_urb, nullptr);
  EXPECT_EQ(submitted_urb->type, USBDEVFS_URB_TYPE_ISO);
  EXPECT_EQ(submitted_urb->endpoint, USB_DIR_IN | 1);
  ASSERT_EQ(submitted_urb->number_of_packets, static_cast<int>(kNumPackets));
  EXPECT_EQ(submitted_urb->buffer_length,
            static_cast<int>(kNumPackets * kPacketLength));

  submitted_urb->status = 0;
  // SAFETY: UsbDeviceHandleUsbfs::Transfer::operator new allocates
  // `number_of_packets` trailing `usbdevfs_iso_packet_desc` entries after
  // `submitted_urb`.
  auto iso_frame_desc =
      UNSAFE_BUFFERS(base::span(submitted_urb->iso_frame_desc, kNumPackets));
  for (auto& desc : iso_frame_desc) {
    EXPECT_EQ(desc.length, kPacketLength);
    desc.actual_length = kPacketLength;
    desc.status = 0;
  }

  // Reap the URB on `blocking_task_runner` so `TransferComplete()` runs the
  // callback and deletes the over-allocated `Transfer`.
  blocking_task_runner->PostTask(
      FROM_HERE, base::BindLambdaForTesting([helper_ptr, submitted_urb]() {
        helper_ptr->NotifyReapedUrbs({submitted_urb});
      }));

  auto [buffer, packets] = transfer_future.Take();
  ASSERT_NE(buffer, nullptr);
  EXPECT_EQ(buffer->size(), kNumPackets * kPacketLength);
  ASSERT_EQ(packets.size(), kNumPackets);
  for (const auto& packet : packets) {
    EXPECT_EQ(packet->length, kPacketLength);
    EXPECT_EQ(packet->transferred_length, kPacketLength);
    EXPECT_EQ(packet->status, mojom::UsbTransferStatus::COMPLETED);
  }

  handle->Close();
  handle.reset();
  ASSERT_TRUE(destroyed_future.Wait());
}

// Verifies that completing an isochronous OUT transfer with trailing
// `usbdevfs_iso_packet_desc` entries frees `Transfer` without a PartitionAlloc
// sized-deallocation bucket mismatch (crbug.com/600188541).
TEST_F(UsbDeviceHandleUsbfsTest, IsochronousTransferOutCompletes) {
  scoped_refptr<base::SequencedTaskRunner> blocking_task_runner =
      UsbService::CreateBlockingTaskRunner();
  auto helper =
      std::make_unique<testing::NiceMock<MockBlockingTaskRunnerHelper>>();
  MockBlockingTaskRunnerHelper* helper_ptr = helper.get();

  TestFuture<void> destroyed_future;
  auto handle =
      CreateTestHandle(usb_device_, blocking_task_runner, std::move(helper),
                       destroyed_future.GetCallback());

  TestFuture<bool> claim_future;
  handle->ClaimInterface(0, claim_future.GetCallback());
  ASSERT_TRUE(claim_future.Get());

  // Use 32 packets so `sizeof(Transfer) + kNumPackets *
  // sizeof(usbdevfs_iso_packet_desc)` crosses a PartitionAlloc bucket boundary.
  constexpr size_t kNumPackets = 32;
  constexpr uint32_t kPacketLength = 64;
  std::vector<uint32_t> packet_lengths(kNumPackets, kPacketLength);
  auto out_buffer =
      base::MakeRefCounted<base::RefCountedBytes>(kNumPackets * kPacketLength);

  usbdevfs_urb* submitted_urb = nullptr;
  EXPECT_CALL(*handle, SubmitUrb).WillOnce([&submitted_urb](usbdevfs_urb* urb) {
    submitted_urb = urb;
    return 0;
  });

  TestFuture<scoped_refptr<base::RefCountedBytes>,
             std::vector<mojom::UsbIsochronousPacketPtr>>
      transfer_future;
  handle->IsochronousTransferOut(/*endpoint_number=*/1, out_buffer,
                                 packet_lengths, /*timeout=*/0,
                                 transfer_future.GetCallback());

  ASSERT_NE(submitted_urb, nullptr);
  EXPECT_EQ(submitted_urb->type, USBDEVFS_URB_TYPE_ISO);
  EXPECT_EQ(submitted_urb->endpoint, USB_DIR_OUT | 1);
  ASSERT_EQ(submitted_urb->number_of_packets, static_cast<int>(kNumPackets));
  EXPECT_EQ(submitted_urb->buffer_length,
            static_cast<int>(kNumPackets * kPacketLength));

  submitted_urb->status = 0;
  // SAFETY: UsbDeviceHandleUsbfs::Transfer::operator new allocates
  // `number_of_packets` trailing `usbdevfs_iso_packet_desc` entries after
  // `submitted_urb`.
  auto iso_frame_desc =
      UNSAFE_BUFFERS(base::span(submitted_urb->iso_frame_desc, kNumPackets));
  for (auto& desc : iso_frame_desc) {
    EXPECT_EQ(desc.length, kPacketLength);
    desc.actual_length = kPacketLength;
    desc.status = 0;
  }

  // Reap the URB on `blocking_task_runner` so `TransferComplete()` runs the
  // callback and deletes the over-allocated `Transfer`.
  blocking_task_runner->PostTask(
      FROM_HERE, base::BindLambdaForTesting([helper_ptr, submitted_urb]() {
        helper_ptr->NotifyReapedUrbs({submitted_urb});
      }));

  auto [buffer, packets] = transfer_future.Take();
  EXPECT_EQ(buffer, out_buffer);
  ASSERT_EQ(packets.size(), kNumPackets);
  for (const auto& packet : packets) {
    EXPECT_EQ(packet->length, kPacketLength);
    EXPECT_EQ(packet->transferred_length, kPacketLength);
    EXPECT_EQ(packet->status, mojom::UsbTransferStatus::COMPLETED);
  }

  handle->Close();
  handle.reset();
  ASSERT_TRUE(destroyed_future.Wait());
}

// Verifies that an immediate `SubmitUrb()` failure for an isochronous transfer
// deletes the over-allocated `Transfer` without a PartitionAlloc
// sized-deallocation bucket mismatch (crbug.com/600188541).
TEST_F(UsbDeviceHandleUsbfsTest, IsochronousTransferSubmitFailure) {
  scoped_refptr<base::SequencedTaskRunner> blocking_task_runner =
      UsbService::CreateBlockingTaskRunner();
  auto helper =
      std::make_unique<testing::NiceMock<MockBlockingTaskRunnerHelper>>();

  TestFuture<void> destroyed_future;
  auto handle =
      CreateTestHandle(usb_device_, blocking_task_runner, std::move(helper),
                       destroyed_future.GetCallback());

  TestFuture<bool> claim_future;
  handle->ClaimInterface(0, claim_future.GetCallback());
  ASSERT_TRUE(claim_future.Get());

  // Use 32 packets so `sizeof(Transfer) + kNumPackets *
  // sizeof(usbdevfs_iso_packet_desc)` crosses a PartitionAlloc bucket boundary.
  constexpr size_t kNumPackets = 32;
  constexpr uint32_t kPacketLength = 64;
  std::vector<uint32_t> packet_lengths(kNumPackets, kPacketLength);

  EXPECT_CALL(*handle, SubmitUrb).WillOnce([](usbdevfs_urb*) {
    errno = ENODEV;
    return -1;
  });

  TestFuture<scoped_refptr<base::RefCountedBytes>,
             std::vector<mojom::UsbIsochronousPacketPtr>>
      transfer_future;
  // Failed submission frees `Transfer` immediately upon returning from
  // `IsochronousTransferInternal()`.
  handle->IsochronousTransferIn(/*endpoint_number=*/1, packet_lengths,
                                /*timeout=*/0, transfer_future.GetCallback());

  auto [buffer, packets] = transfer_future.Take();
  EXPECT_EQ(buffer, nullptr);
  ASSERT_EQ(packets.size(), kNumPackets);
  for (const auto& packet : packets) {
    EXPECT_EQ(packet->length, kPacketLength);
    EXPECT_EQ(packet->transferred_length, 0u);
    EXPECT_EQ(packet->status, mojom::UsbTransferStatus::TRANSFER_ERROR);
  }

  handle->Close();
  handle.reset();
  ASSERT_TRUE(destroyed_future.Wait());
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(UsbDeviceHandleUsbfsTest,
       CloseViaReleaseFileDescriptorWithUnreapedTimedOutTransfers) {
  scoped_refptr<base::SequencedTaskRunner> blocking_task_runner =
      UsbService::CreateBlockingTaskRunner();
  auto helper =
      std::make_unique<testing::NiceMock<MockBlockingTaskRunnerHelper>>();
  MockBlockingTaskRunnerHelper* helper_ptr = helper.get();

  TestFuture<void> destroyed_future;
  TestFuture<void> release_fd_future;
  auto handle = CreateAndroidTestHandle(
      usb_device_, blocking_task_runner, std::move(helper),
      destroyed_future.GetCallback(), release_fd_future.GetCallback());

  usbdevfs_urb* urb1 = nullptr;
  usbdevfs_urb* urb2 = nullptr;
  EXPECT_CALL(*handle, SubmitUrb)
      .WillOnce([&urb1](usbdevfs_urb* urb) {
        urb1 = urb;
        return 0;
      })
      .WillOnce([&urb2](usbdevfs_urb* urb) {
        urb2 = urb;
        return 0;
      });

  using TransferResultFuture =
      TestFuture<mojom::UsbTransferStatus, scoped_refptr<base::RefCountedBytes>,
                 size_t>;

  TransferResultFuture transfer_future1;
  auto buffer1 = base::MakeRefCounted<base::RefCountedBytes>(
      std::vector<uint8_t>{1, 2, 3, 4});
  handle->ControlTransfer(mojom::UsbTransferDirection::INBOUND,
                          mojom::UsbControlTransferType::STANDARD,
                          mojom::UsbControlTransferRecipient::DEVICE,
                          /*request=*/0, /*value=*/0, /*index=*/0,
                          std::move(buffer1),
                          /*timeout=*/1, transfer_future1.GetCallback());

  TransferResultFuture transfer_future2;
  auto buffer2 = base::MakeRefCounted<base::RefCountedBytes>(
      std::vector<uint8_t>{5, 6, 7, 8});
  handle->ControlTransfer(mojom::UsbTransferDirection::OUTBOUND,
                          mojom::UsbControlTransferType::STANDARD,
                          mojom::UsbControlTransferRecipient::DEVICE,
                          /*request=*/0, /*value=*/0, /*index=*/0,
                          std::move(buffer2),
                          /*timeout=*/1, transfer_future2.GetCallback());

  ASSERT_NE(urb1, nullptr);
  ASSERT_NE(urb2, nullptr);
  EXPECT_EQ(transfer_future1.Get<0>(), mojom::UsbTransferStatus::TIMEOUT);
  EXPECT_EQ(transfer_future2.Get<0>(), mojom::UsbTransferStatus::TIMEOUT);

  // Flush the blocking task runner and main sequence so that DiscardUrb() and
  // UrbDiscarded() have completed and released their references to |handle|.
  TestFuture<void> discard_flushed;
  blocking_task_runner->PostTaskAndReply(FROM_HERE, base::DoNothing(),
                                         discard_flushed.GetCallback());
  ASSERT_TRUE(discard_flushed.Wait());

  // Queue a task on the blocking task runner that simulates the kernel/reaper
  // accessing the URBs right before
  // BlockingTaskRunnerHelper::ReleaseFileDescriptor() runs:
  // - |urb1| is reaped before ReleaseFileDescriptor() runs (cleaned up by
  //   ReapedUrbs()).
  // - |urb2| remains un-reaped when ReleaseFileDescriptor() runs (cleaned up by
  //   FinishCloseComplete()).
  base::WaitableEvent close_called_event;
  blocking_task_runner->PostTask(
      FROM_HERE, base::BindLambdaForTesting(
                     [&close_called_event, helper_ptr, urb1, urb2]() {
                       base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
                       close_called_event.Wait();

                       urb1->status = -ENOENT;
                       urb1->actual_length = 0;

                       urb2->status = -ENOENT;
                       urb2->actual_length = 0;

                       helper_ptr->NotifyReapedUrbs({urb1});
                     }));

  // Close the handle (via ReleaseFileDescriptor) and drop the caller's last
  // reference while the URBs are still pending on the blocking task runner.
  handle->Close();
  handle.reset();

  // The handle and its transfers must remain alive until
  // BlockingTaskRunnerHelper::ReleaseFileDescriptor(), its callback, and
  // FinishCloseComplete() have run.
  EXPECT_FALSE(release_fd_future.IsReady());
  EXPECT_FALSE(destroyed_future.IsReady());

  close_called_event.Signal();
  ASSERT_TRUE(release_fd_future.Wait());
  ASSERT_TRUE(destroyed_future.Wait());
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace

}  // namespace device
