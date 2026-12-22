// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/device/usb/mojo/device_impl.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/queue.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted_memory.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "services/device/public/cpp/device_features.h"
#include "services/device/usb/mock_usb_device.h"
#include "services/device/usb/mock_usb_device_handle.h"
#include "services/device/usb/usb_descriptors.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;
using ::testing::Invoke;

namespace device {

using mojom::UsbControlTransferRecipient;
using mojom::UsbControlTransferType;
using mojom::UsbIsochronousPacketPtr;
using mojom::UsbTransferDirection;
using mojom::UsbTransferStatus;

namespace usb {

namespace {

constexpr size_t kUsbTransferLengthLimit = 32 * 1024 * 1024;

MATCHER_P(BufferSizeIs, size, "") {
  return arg->size() == size;
}

class ConfigBuilder {
 public:
  explicit ConfigBuilder(uint8_t configuration_value)
      : config_(BuildUsbConfigurationInfoPtr(configuration_value,
                                             /*self_powered=*/false,
                                             /*remote_wakeup=*/false,
                                             /*maximum_power=*/0)) {}

  ConfigBuilder(const ConfigBuilder&) = delete;
  ConfigBuilder& operator=(const ConfigBuilder&) = delete;

  ConfigBuilder& AddInterface(uint8_t interface_number,
                              uint8_t alternate_setting,
                              uint8_t class_code,
                              uint8_t subclass_code,
                              uint8_t protocol_code) {
    config_->interfaces.push_back(
        BuildUsbInterfaceInfoPtr(interface_number, alternate_setting,
                                 class_code, subclass_code, protocol_code));
    return *this;
  }

  ConfigBuilder& AddEndpoint(uint8_t interface_number,
                             uint8_t alternate_setting,
                             uint8_t endpoint_address,
                             uint8_t attributes,
                             uint16_t maximum_packet_size,
                             uint8_t polling_interval) {
    for (auto& interface : config_->interfaces) {
      if (interface->interface_number == interface_number) {
        for (auto& alternate : interface->alternates) {
          if (alternate->alternate_setting == alternate_setting) {
            alternate->endpoints.push_back(
                BuildUsbEndpointInfoPtr(endpoint_address, attributes,
                                        maximum_packet_size, polling_interval));
            return *this;
          }
        }
      }
    }
    return *this;
  }

  mojom::UsbConfigurationInfoPtr Build() { return std::move(config_); }

 private:
  mojom::UsbConfigurationInfoPtr config_;
};

void ExpectResultAndThen(bool expected_result,
                         base::OnceClosure continuation,
                         bool actual_result) {
  EXPECT_EQ(expected_result, actual_result);
  std::move(continuation).Run();
}

void ExpectTransferInAndThen(mojom::UsbTransferStatus expected_status,
                             const std::vector<uint8_t>& expected_bytes,
                             base::OnceClosure continuation,
                             mojom::UsbTransferStatus actual_status,
                             base::span<const uint8_t> actual_bytes) {
  EXPECT_EQ(expected_status, actual_status);
  ASSERT_EQ(expected_bytes.size(), actual_bytes.size());
  for (size_t i = 0; i < actual_bytes.size(); ++i) {
    EXPECT_EQ(expected_bytes[i], actual_bytes[i])
        << "Contents differ at index: " << i;
  }
  std::move(continuation).Run();
}

void ExpectPacketsOutAndThen(
    const std::vector<uint32_t>& expected_packets,
    base::OnceClosure continuation,
    std::vector<UsbIsochronousPacketPtr> actual_packets) {
  ASSERT_EQ(expected_packets.size(), actual_packets.size());
  for (size_t i = 0; i < expected_packets.size(); ++i) {
    EXPECT_EQ(expected_packets[i], actual_packets[i]->transferred_length)
        << "Packet lengths differ at index: " << i;
    EXPECT_EQ(mojom::UsbTransferStatus::COMPLETED, actual_packets[i]->status)
        << "Packet at index " << i << " not completed.";
  }
  std::move(continuation).Run();
}

void ExpectPacketsInAndThen(
    const std::vector<uint8_t>& expected_bytes,
    const std::vector<uint32_t>& expected_packets,
    base::OnceClosure continuation,
    base::span<const uint8_t> actual_bytes,
    std::vector<UsbIsochronousPacketPtr> actual_packets) {
  ASSERT_EQ(expected_packets.size(), actual_packets.size());
  for (size_t i = 0; i < expected_packets.size(); ++i) {
    EXPECT_EQ(expected_packets[i], actual_packets[i]->transferred_length)
        << "Packet lengths differ at index: " << i;
    EXPECT_EQ(mojom::UsbTransferStatus::COMPLETED, actual_packets[i]->status)
        << "Packet at index " << i << " not completed.";
  }
  ASSERT_EQ(expected_bytes.size(), actual_bytes.size());
  for (size_t i = 0; i < actual_bytes.size(); ++i) {
    EXPECT_EQ(expected_bytes[i], actual_bytes[i])
        << "Contents differ at index: " << i;
  }
  std::move(continuation).Run();
}

void ExpectTransferStatusAndThen(mojom::UsbTransferStatus expected_status,
                                 base::OnceClosure continuation,
                                 mojom::UsbTransferStatus actual_status) {
  EXPECT_EQ(expected_status, actual_status);
  std::move(continuation).Run();
}

class MockUsbDeviceClient : public mojom::UsbDeviceClient {
 public:
  MockUsbDeviceClient() = default;
  ~MockUsbDeviceClient() override = default;

  mojo::PendingRemote<mojom::UsbDeviceClient> CreateInterfacePtrAndBind() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  MOCK_METHOD0(OnDeviceOpened, void());
  MOCK_METHOD0(OnDeviceClosed, void());

 private:
  mojo::Receiver<mojom::UsbDeviceClient> receiver_{this};
};

class USBDeviceImplTest : public testing::Test {
 public:
  USBDeviceImplTest() = default;

  USBDeviceImplTest(const USBDeviceImplTest&) = delete;
  USBDeviceImplTest& operator=(const USBDeviceImplTest&) = delete;

  ~USBDeviceImplTest() override = default;

  void TearDown() override { base::RunLoop().RunUntilIdle(); }

 protected:
  MockUsbDevice& mock_device() { return *mock_device_.get(); }
  bool is_device_open() const { return open_count_ > 0; }
  MockUsbDeviceHandle& mock_handle() { return *mock_handle_.get(); }

  void WaitForDeviceClose() {
    if (!is_device_open()) {
      return;
    }
    base::RunLoop run_loop;
    device_close_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void set_allow_reset(bool allow_reset) { allow_reset_ = allow_reset; }

  // Creates a mock device and binds a Device proxy to a Device service impl
  // wrapping the mock device.
  mojo::Remote<mojom::UsbDevice> GetMockDeviceProxy(
      uint16_t vendor_id,
      uint16_t product_id,
      const std::string& manufacturer,
      const std::string& product,
      const std::string& serial,
      base::span<const uint8_t> blocked_interface_classes,
      bool allow_security_key_requests,
      mojo::PendingRemote<mojom::UsbDeviceClient> client,
      bool allow_unrestricted_access = false) {
    mock_device_ =
        new MockUsbDevice(vendor_id, product_id, manufacturer, product, serial);
    mock_handle_ = new MockUsbDeviceHandle(mock_device_.get());

    mojo::Remote<mojom::UsbDevice> proxy;
    DeviceImpl::Create(mock_device_, proxy.BindNewPipeAndPassReceiver(),
                       std::move(client), blocked_interface_classes,
                       allow_security_key_requests, allow_unrestricted_access);

    // Set up mock handle calls to respond based on mock device configs
    // established by the test.
    ON_CALL(mock_device(), OpenInternal(_))
        .WillByDefault(Invoke(this, &USBDeviceImplTest::OpenMockHandle));
    ON_CALL(mock_handle(), Close())
        .WillByDefault(Invoke(this, &USBDeviceImplTest::CloseMockHandle));
    ON_CALL(mock_handle(), SetConfigurationInternal(_, _))
        .WillByDefault(Invoke(this, &USBDeviceImplTest::SetConfiguration));
    ON_CALL(mock_handle(), ClaimInterfaceInternal(_, _))
        .WillByDefault(Invoke(this, &USBDeviceImplTest::ClaimInterface));
    ON_CALL(mock_handle(), ReleaseInterfaceInternal(_, _))
        .WillByDefault(Invoke(this, &USBDeviceImplTest::ReleaseInterface));
    ON_CALL(mock_handle(), SetInterfaceAlternateSettingInternal(_, _, _))
        .WillByDefault(
            Invoke(this, &USBDeviceImplTest::SetInterfaceAlternateSetting));
    ON_CALL(mock_handle(), ResetDeviceInternal(_))
        .WillByDefault(Invoke(this, &USBDeviceImplTest::ResetDevice));
    ON_CALL(mock_handle(), ControlTransferInternal(_, _, _, _, _, _, _, _, _))
        .WillByDefault(Invoke(this, &USBDeviceImplTest::ControlTransfer));
    ON_CALL(mock_handle(), GenericTransferInternal(_, _, _, _, _))
        .WillByDefault(Invoke(this, &USBDeviceImplTest::GenericTransfer));
    ON_CALL(mock_handle(), IsochronousTransferInInternal(_, _, _, _))
        .WillByDefault(Invoke(this, &USBDeviceImplTest::IsochronousTransferIn));
    ON_CALL(mock_handle(), IsochronousTransferOutInternal(_, _, _, _, _))
        .WillByDefault(
            Invoke(this, &USBDeviceImplTest::IsochronousTransferOut));
    ON_CALL(mock_handle(), FindInterfaceByEndpoint(_))
        .WillByDefault(
            Invoke(this, &USBDeviceImplTest::FindInterfaceByEndpoint));

    return proxy;
  }

  mojo::Remote<mojom::UsbDevice> GetMockDeviceProxy(
      mojo::PendingRemote<mojom::UsbDeviceClient> client) {
    return GetMockDeviceProxy(0x1234, 0x5678, "ACME", "Frobinator", "ABCDEF",
                              /*blocked_interface_classes=*/{},
                              /*allow_security_key_requests=*/false,
                              std::move(client));
  }

  mojo::Remote<mojom::UsbDevice> GetMockSecurityKeyDeviceProxy() {
    return GetMockDeviceProxy(0x1234, 0x5678, "ACME", "Frobinator", "ABCDEF",
                              /*blocked_interface_classes=*/{},
                              /*allow_security_key_requests=*/true,
                              /*client=*/mojo::NullRemote());
  }

  mojo::Remote<mojom::UsbDevice> GetMockDeviceProxyWithBlockedInterfaces(
      base::span<const uint8_t> blocked_interface_classes) {
    return GetMockDeviceProxy(0x1234, 0x5678, "ACME", "Frobinator", "ABCDEF",
                              blocked_interface_classes,
                              /*allow_security_key_requests=*/false,
                              /*client=*/mojo::NullRemote());
  }

  mojo::Remote<mojom::UsbDevice> GetMockDeviceProxy() {
    return GetMockDeviceProxy(/*client=*/mojo::NullRemote());
  }

  mojo::Remote<mojom::UsbDevice> GetNewMockDeviceProxyForExistingDevice() {
    mojo::Remote<mojom::UsbDevice> proxy;
    DeviceImpl::Create(mock_device_, proxy.BindNewPipeAndPassReceiver(),
                       mojo::NullRemote(),
                       /*blocked_interface_classes=*/{},
                       /*allow_security_key_requests=*/false,
                       /*allow_unrestricted_access=*/false);
    return proxy;
  }

  void AddMockConfig(mojom::UsbConfigurationInfoPtr config) {
    DCHECK(!mock_configs_.contains(config->configuration_value));
    mock_configs_.insert(
        std::make_pair(config->configuration_value, config.get()));
    mock_device_->AddMockConfig(std::move(config));
  }

  void AddMockInboundData(const std::vector<uint8_t>& data) {
    mock_inbound_data_.push(data);
  }

  void AddMockInboundPackets(const std::vector<uint8_t>& data,
                             std::vector<UsbIsochronousPacketPtr> packets) {
    mock_inbound_data_.push(data);
    mock_inbound_packets_.push(std::move(packets));
  }

  void AddMockOutboundData(const std::vector<uint8_t>& data) {
    mock_outbound_data_.push(data);
  }

  void AddMockOutboundPackets(const std::vector<uint8_t>& data,
                              std::vector<UsbIsochronousPacketPtr> packets) {
    mock_outbound_data_.push(data);
    mock_outbound_packets_.push(std::move(packets));
  }

  void ConfigureAndClaimInterface(mojom::UsbDevice* device,
                                  uint8_t configuration_value,
                                  uint8_t interface_number) {
    EXPECT_CALL(mock_handle(),
                SetConfigurationInternal(configuration_value, _));
    base::test::TestFuture<bool> set_config_future;
    device->SetConfiguration(configuration_value,
                             set_config_future.GetCallback());
    EXPECT_TRUE(set_config_future.Get());

    EXPECT_CALL(mock_handle(), ClaimInterfaceInternal(interface_number, _));
    base::test::TestFuture<mojom::UsbClaimInterfaceResult>
        claim_interface_future;
    device->ClaimInterface(interface_number,
                           claim_interface_future.GetCallback());
    EXPECT_EQ(claim_interface_future.Get(),
              mojom::UsbClaimInterfaceResult::kSuccess);
  }

 private:
  void OpenMockHandle(UsbDevice::OpenCallback& callback) {
    open_count_++;
    // Simulate the asynchronous device opening process.
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, base::BindOnce(std::move(callback), mock_handle_),
        base::Milliseconds(1));
  }

  void CloseMockHandle() {
    EXPECT_GT(open_count_, 0);
    open_count_--;
    if (open_count_ == 0 && device_close_closure_) {
      std::move(device_close_closure_).Run();
    }
  }

  void SetConfiguration(uint8_t value,
                        UsbDeviceHandle::ResultCallback& callback) {
    if (mock_configs_.find(value) != mock_configs_.end()) {
      mock_device_->ActiveConfigurationChanged(value);
      std::move(callback).Run(true);
    } else {
      std::move(callback).Run(false);
    }
  }

  void ClaimInterface(uint8_t interface_number,
                      UsbDeviceHandle::ResultCallback& callback) {
    for (const auto& config : mock_configs_) {
      for (const auto& interface : config.second->interfaces) {
        if (interface->interface_number == interface_number) {
          claimed_interfaces_.insert(interface_number);
          std::move(callback).Run(true);
          return;
        }
      }
    }
    std::move(callback).Run(false);
  }

  void ReleaseInterface(uint8_t interface_number,
                        UsbDeviceHandle::ResultCallback& callback) {
    if (claimed_interfaces_.contains(interface_number)) {
      claimed_interfaces_.erase(interface_number);
      std::move(callback).Run(true);
    } else {
      std::move(callback).Run(false);
    }
  }

  const mojom::UsbInterfaceInfo* FindInterfaceByEndpoint(
      uint8_t endpoint_address) {
    const mojom::UsbConfigurationInfo* config =
        mock_device().GetActiveConfiguration();
    if (!config) {
      return nullptr;
    }

    for (const auto& interface : config->interfaces) {
      if (!claimed_interfaces_.contains(interface->interface_number)) {
        continue;
      }

      for (const auto& alternate : interface->alternates) {
        for (const auto& endpoint : alternate->endpoints) {
          uint8_t address = endpoint->endpoint_number;
          if (endpoint->direction == mojom::UsbTransferDirection::INBOUND) {
            address |= 0x80;
          }
          if (address == endpoint_address) {
            return interface.get();
          }
        }
      }
    }
    return nullptr;
  }

  void SetInterfaceAlternateSetting(uint8_t interface_number,
                                    uint8_t alternate_setting,
                                    UsbDeviceHandle::ResultCallback& callback) {
    for (const auto& config : mock_configs_) {
      CombinedInterfaceInfo interface = FindInterfaceInfoFromConfig(
          config.second, interface_number, alternate_setting);
      if (interface.IsValid()) {
        std::move(callback).Run(true);
        return;
      }
    }
    std::move(callback).Run(false);
  }

  void ResetDevice(UsbDeviceHandle::ResultCallback& callback) {
    std::move(callback).Run(allow_reset_);
  }

  void InboundTransfer(UsbDeviceHandle::TransferCallback callback) {
    ASSERT_GE(mock_inbound_data_.size(), 1u);
    const std::vector<uint8_t>& bytes = mock_inbound_data_.front();
    size_t length = bytes.size();
    auto buffer = base::MakeRefCounted<base::RefCountedBytes>(bytes);
    mock_inbound_data_.pop();
    std::move(callback).Run(UsbTransferStatus::COMPLETED, buffer, length);
  }

  void OutboundTransfer(scoped_refptr<base::RefCountedBytes> buffer,
                        UsbDeviceHandle::TransferCallback callback) {
    ASSERT_GE(mock_outbound_data_.size(), 1u);
    const std::vector<uint8_t>& bytes = mock_outbound_data_.front();
    ASSERT_EQ(bytes.size(), buffer->size());
    auto buffer_span = base::span<const uint8_t>(*buffer);
    for (size_t i = 0; i < bytes.size(); ++i) {
      EXPECT_EQ(bytes[i], buffer_span[i]) << "Contents differ at index: " << i;
    }
    mock_outbound_data_.pop();
    std::move(callback).Run(UsbTransferStatus::COMPLETED, buffer,
                            buffer->size());
  }

  void ControlTransfer(UsbTransferDirection direction,
                       UsbControlTransferType request_type,
                       UsbControlTransferRecipient recipient,
                       uint8_t request,
                       uint16_t value,
                       uint16_t index,
                       scoped_refptr<base::RefCountedBytes> buffer,
                       unsigned int timeout,
                       UsbDeviceHandle::TransferCallback& callback) {
    if (direction == UsbTransferDirection::INBOUND)
      InboundTransfer(std::move(callback));
    else
      OutboundTransfer(buffer, std::move(callback));
  }

  void GenericTransfer(UsbTransferDirection direction,
                       uint8_t endpoint,
                       scoped_refptr<base::RefCountedBytes> buffer,
                       unsigned int timeout,
                       UsbDeviceHandle::TransferCallback& callback) {
    if (direction == UsbTransferDirection::INBOUND)
      InboundTransfer(std::move(callback));
    else
      OutboundTransfer(buffer, std::move(callback));
  }

  void IsochronousTransferIn(
      uint8_t endpoint_number,
      const std::vector<uint32_t>& packet_lengths,
      unsigned int timeout,
      UsbDeviceHandle::IsochronousTransferCallback& callback) {
    ASSERT_FALSE(mock_inbound_data_.empty());
    const std::vector<uint8_t>& bytes = mock_inbound_data_.front();
    auto buffer = base::MakeRefCounted<base::RefCountedBytes>(bytes);
    mock_inbound_data_.pop();

    ASSERT_FALSE(mock_inbound_packets_.empty());
    std::vector<UsbIsochronousPacketPtr> packets =
        std::move(mock_inbound_packets_.front());
    mock_inbound_packets_.pop();

    ASSERT_EQ(packets.size(), packet_lengths.size());
    for (size_t i = 0; i < packets.size(); ++i) {
      if (packets[i]->status == mojom::UsbTransferStatus::COMPLETED) {
        EXPECT_EQ(packets[i]->length, packet_lengths[i])
            << "Packet lengths differ at index: " << i;
      }
    }

    std::move(callback).Run(buffer, std::move(packets));
  }

  void IsochronousTransferOut(
      uint8_t endpoint_number,
      scoped_refptr<base::RefCountedBytes> buffer,
      const std::vector<uint32_t>& packet_lengths,
      unsigned int timeout,
      UsbDeviceHandle::IsochronousTransferCallback& callback) {
    ASSERT_FALSE(mock_outbound_data_.empty());
    const std::vector<uint8_t>& bytes = mock_outbound_data_.front();
    ASSERT_EQ(buffer->size(), bytes.size());
    auto buffer_span = base::span<const uint8_t>(*buffer);
    for (size_t i = 0; i < bytes.size(); ++i) {
      EXPECT_EQ(bytes[i], buffer_span[i]) << "Contents differ at index: " << i;
    }
    mock_outbound_data_.pop();

    ASSERT_FALSE(mock_outbound_packets_.empty());
    std::vector<UsbIsochronousPacketPtr> packets =
        std::move(mock_outbound_packets_.front());
    mock_outbound_packets_.pop();

    ASSERT_EQ(packets.size(), packet_lengths.size());
    for (size_t i = 0; i < packets.size(); ++i) {
      if (packets[i]->status == mojom::UsbTransferStatus::COMPLETED) {
        EXPECT_EQ(packets[i]->length, packet_lengths[i])
            << "Packet lengths differ at index: " << i;
      }
    }

    std::move(callback).Run(buffer, std::move(packets));
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  scoped_refptr<MockUsbDevice> mock_device_;
  scoped_refptr<MockUsbDeviceHandle> mock_handle_;
  int open_count_ = 0;
  bool allow_reset_ = false;

  std::map<uint8_t, raw_ptr<const mojom::UsbConfigurationInfo>> mock_configs_;

  base::queue<std::vector<uint8_t>> mock_inbound_data_;
  base::queue<std::vector<uint8_t>> mock_outbound_data_;
  base::queue<std::vector<UsbIsochronousPacketPtr>> mock_inbound_packets_;
  base::queue<std::vector<UsbIsochronousPacketPtr>> mock_outbound_packets_;

  std::set<uint8_t> claimed_interfaces_;
  base::OnceClosure device_close_closure_;
};

}  // namespace

TEST_F(USBDeviceImplTest, Disconnect) {
  MockUsbDeviceClient device_client;
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxy(device_client.CreateInterfacePtrAndBind());

  EXPECT_FALSE(is_device_open());

  EXPECT_CALL(mock_device(), OpenInternal(_));
  EXPECT_CALL(device_client, OnDeviceOpened());

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  EXPECT_CALL(mock_handle(), Close());
  EXPECT_CALL(device_client, OnDeviceClosed());

  base::RunLoop loop;
  device.set_disconnect_handler(loop.QuitClosure());
  mock_device().NotifyDeviceRemoved();
  loop.Run();

  device_client.FlushForTesting();
}

TEST_F(USBDeviceImplTest, Open) {
  MockUsbDeviceClient device_client;
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxy(device_client.CreateInterfacePtrAndBind());

  EXPECT_FALSE(is_device_open());

  EXPECT_CALL(mock_device(), OpenInternal(_));
  EXPECT_CALL(device_client, OnDeviceOpened());

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    auto result = future.Take();
    EXPECT_TRUE(result->is_error());
    EXPECT_EQ(result->get_error(), mojom::UsbOpenDeviceError::ALREADY_OPEN);
  }

  EXPECT_CALL(mock_handle(), Close());
  EXPECT_CALL(device_client, OnDeviceClosed());

  device.reset();
  base::RunLoop().RunUntilIdle();
}

TEST_F(USBDeviceImplTest, OpenFailure) {
  MockUsbDeviceClient device_client;
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxy(device_client.CreateInterfacePtrAndBind());

  EXPECT_CALL(mock_device(), OpenInternal(_))
      .WillOnce([](UsbDevice::OpenCallback& callback) {
        std::move(callback).Run(nullptr);
      });
  EXPECT_CALL(device_client, OnDeviceOpened()).Times(0);
  EXPECT_CALL(device_client, OnDeviceClosed()).Times(0);

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    auto result = future.Take();
    EXPECT_TRUE(result->is_error());
    EXPECT_EQ(result->get_error(), mojom::UsbOpenDeviceError::ACCESS_DENIED);
  }

  // A second attempt can succeed.
  EXPECT_CALL(mock_device(), OpenInternal(_));
  EXPECT_CALL(device_client, OnDeviceOpened());
  EXPECT_CALL(device_client, OnDeviceClosed());

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  device.reset();
  base::RunLoop().RunUntilIdle();
}

TEST_F(USBDeviceImplTest, OpenDelayedFailure) {
  MockUsbDeviceClient device_client;
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxy(device_client.CreateInterfacePtrAndBind());

  UsbDevice::OpenCallback saved_callback;
  EXPECT_CALL(mock_device(), OpenInternal(_))
      .WillOnce([&saved_callback](UsbDevice::OpenCallback& callback) {
        saved_callback = std::move(callback);
      });
  EXPECT_CALL(device_client, OnDeviceOpened()).Times(0);
  EXPECT_CALL(device_client, OnDeviceClosed()).Times(0);

  device->Open(base::BindOnce(
      [](mojom::UsbOpenDeviceResultPtr result) { NOTREACHED(); }));
  device.reset();
  base::RunLoop().RunUntilIdle();

  std::move(saved_callback).Run(nullptr);
}

TEST_F(USBDeviceImplTest, MultipleOpenNotAllowed) {
  MockUsbDeviceClient device_client;
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxy(device_client.CreateInterfacePtrAndBind());

  device->Open(
      base::BindLambdaForTesting([&](mojom::UsbOpenDeviceResultPtr result) {
        EXPECT_TRUE(result->is_success());
      }));

  base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
  device->Open(future.GetCallback());
  auto result = future.Take();
  EXPECT_TRUE(result->is_error());
  EXPECT_EQ(result->get_error(), mojom::UsbOpenDeviceError::ALREADY_OPEN);
}

TEST_F(USBDeviceImplTest, Close) {
  MockUsbDeviceClient device_client;
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxy(device_client.CreateInterfacePtrAndBind());

  EXPECT_FALSE(is_device_open());

  EXPECT_CALL(mock_device(), OpenInternal(_));
  EXPECT_CALL(device_client, OnDeviceOpened());

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  EXPECT_CALL(mock_handle(), Close());
  EXPECT_CALL(device_client, OnDeviceClosed());

  {
    base::RunLoop loop;
    device->Close(loop.QuitClosure());
    loop.Run();
  }

  EXPECT_FALSE(is_device_open());
}

TEST_F(USBDeviceImplTest, SetInvalidConfiguration) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(42, _));

  {
    // SetConfiguration should fail because 42 is not a valid mock
    // configuration.
    base::RunLoop loop;
    device->SetConfiguration(
        42, base::BindOnce(&ExpectResultAndThen, false, loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), Close());
}

TEST_F(USBDeviceImplTest, SetValidConfiguration) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(42, _));

  AddMockConfig(ConfigBuilder(42).Build());

  {
    // SetConfiguration should succeed because 42 is a valid mock configuration.
    base::RunLoop loop;
    device->SetConfiguration(
        42, base::BindOnce(&ExpectResultAndThen, true, loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), Close());
}

// Verify that the result of Reset() reflects the underlying UsbDeviceHandle's
// ResetDevice() result.
TEST_F(USBDeviceImplTest, Reset) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  EXPECT_CALL(mock_handle(), ResetDeviceInternal(_));

  set_allow_reset(true);

  {
    base::RunLoop loop;
    device->Reset(
        base::BindOnce(&ExpectResultAndThen, true, loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), ResetDeviceInternal(_));

  set_allow_reset(false);

  {
    base::RunLoop loop;
    device->Reset(
        base::BindOnce(&ExpectResultAndThen, false, loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), Close());
}

// Defense-in-depth test for crbug.com/580840741: refuse non-control transfers
// and `ClearHalt()` if `FindInterfaceByEndpoint()` resolves to a protected
// interface class or a stale interface pointer from an inactive configuration.
TEST_F(USBDeviceImplTest, TransfersBlockedForProtectedOrStaleInterface) {
  constexpr uint8_t kSmartCardClass = 0x0B;
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxyWithBlockedInterfaces(
          base::span_from_ref(kSmartCardClass));

  EXPECT_CALL(mock_device(), OpenInternal(_));
  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/0,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/0xFF, /*subclass_code=*/0,
                                  /*protocol_code=*/0)
                    .AddEndpoint(/*interface_number=*/0,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/0x81,
                                 /*attributes=*/0x02,
                                 /*maximum_packet_size=*/64,
                                 /*polling_interval=*/0)
                    .Build());
  AddMockConfig(ConfigBuilder(/*configuration_value=*/2)
                    .AddInterface(/*interface_number=*/0,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/kSmartCardClass,
                                  /*subclass_code=*/0, /*protocol_code=*/0)
                    .AddEndpoint(/*interface_number=*/0,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/0x81,
                                 /*attributes=*/0x02,
                                 /*maximum_packet_size=*/64,
                                 /*polling_interval=*/0)
                    .AddEndpoint(/*interface_number=*/0,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/0x01,
                                 /*attributes=*/0x02,
                                 /*maximum_packet_size=*/64,
                                 /*polling_interval=*/0)
                    .Build());

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(2, _));
  {
    base::test::TestFuture<bool> future;
    device->SetConfiguration(/*value=*/2, future.GetCallback());
    EXPECT_TRUE(future.Get());
  }

  const mojom::UsbInterfaceInfo* config1_vendor_iface =
      mock_device().configurations()[0]->interfaces[0].get();
  const mojom::UsbInterfaceInfo* config2_ccid_iface =
      mock_device().configurations()[1]->interfaces[0].get();

  // Case 1: endpoint resolves to the active configuration's protected CCID
  // interface (simulating a stale interface-number rebind).
  ON_CALL(mock_handle(), FindInterfaceByEndpoint(_))
      .WillByDefault(testing::Return(config2_ccid_iface));
  EXPECT_CALL(mock_handle(), GenericTransferInternal(_, _, _, _, _)).Times(0);
  EXPECT_CALL(mock_handle(), IsochronousTransferInInternal(_, _, _, _))
      .Times(0);
  EXPECT_CALL(mock_handle(), IsochronousTransferOutInternal(_, _, _, _, _))
      .Times(0);
  EXPECT_CALL(mock_handle(), ClearHaltInternal(_, _, _)).Times(0);

  {
    base::test::TestFuture<mojom::UsbTransferStatus> future;
    device->GenericTransferIn(
        /*endpoint_number=*/1, /*length=*/64, /*timeout=*/0,
        base::BindOnce(
            [](base::OnceCallback<void(mojom::UsbTransferStatus)> cb,
               mojom::UsbTransferStatus status,
               base::span<const uint8_t> /*data*/) {
              std::move(cb).Run(status);
            },
            future.GetCallback()));
    EXPECT_EQ(future.Get(), mojom::UsbTransferStatus::PERMISSION_DENIED);
  }
  {
    base::test::TestFuture<mojom::UsbTransferStatus> future;
    device->GenericTransferOut(/*endpoint_number=*/1,
                               std::vector<uint8_t>{1, 2, 3}, /*timeout=*/0,
                               future.GetCallback());
    EXPECT_EQ(future.Get(), mojom::UsbTransferStatus::PERMISSION_DENIED);
  }
  {
    base::test::TestFuture<std::vector<UsbIsochronousPacketPtr>> future;
    device->IsochronousTransferIn(
        /*endpoint_number=*/1, /*packet_lengths=*/{8}, /*timeout=*/0,
        base::BindOnce(
            [](base::OnceCallback<void(std::vector<UsbIsochronousPacketPtr>)>
                   cb,
               base::span<const uint8_t> /*data*/,
               std::vector<UsbIsochronousPacketPtr> packets) {
              std::move(cb).Run(std::move(packets));
            },
            future.GetCallback()));
    ASSERT_EQ(future.Get().size(), 1u);
    EXPECT_EQ(future.Get()[0]->status,
              mojom::UsbTransferStatus::PERMISSION_DENIED);
  }
  {
    base::test::TestFuture<std::vector<UsbIsochronousPacketPtr>> future;
    device->IsochronousTransferOut(
        /*endpoint_number=*/1, std::vector<uint8_t>(8),
        /*packet_lengths=*/{8}, /*timeout=*/0, future.GetCallback());
    ASSERT_EQ(future.Get().size(), 1u);
    EXPECT_EQ(future.Get()[0]->status,
              mojom::UsbTransferStatus::PERMISSION_DENIED);
  }
  {
    base::test::TestFuture<bool> future;
    device->ClearHalt(UsbTransferDirection::INBOUND, /*endpoint_number=*/1,
                      future.GetCallback());
    EXPECT_FALSE(future.Get());
  }

  // Case 2: endpoint resolves to a stale vendor interface pointer from
  // inactive configuration 1 while configuration 2 is active.
  ON_CALL(mock_handle(), FindInterfaceByEndpoint(_))
      .WillByDefault(testing::Return(config1_vendor_iface));
  {
    base::test::TestFuture<mojom::UsbTransferStatus> future;
    device->GenericTransferIn(
        /*endpoint_number=*/1, /*length=*/64, /*timeout=*/0,
        base::BindOnce(
            [](base::OnceCallback<void(mojom::UsbTransferStatus)> cb,
               mojom::UsbTransferStatus status,
               base::span<const uint8_t> /*data*/) {
              std::move(cb).Run(status);
            },
            future.GetCallback()));
    EXPECT_EQ(future.Get(), mojom::UsbTransferStatus::PERMISSION_DENIED);
  }
  {
    base::test::TestFuture<bool> future;
    device->ClearHalt(UsbTransferDirection::INBOUND, /*endpoint_number=*/1,
                      future.GetCallback());
    EXPECT_FALSE(future.Get());
  }

  EXPECT_CALL(mock_handle(), Close());
}

TEST_F(USBDeviceImplTest, TransfersAllowStaleInterfaceWhenKillSwitchDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kWebUsbClearClaimsOnSetConfiguration);

  constexpr uint8_t kSmartCardClass = 0x0B;
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxyWithBlockedInterfaces(
          base::span_from_ref(kSmartCardClass));

  EXPECT_CALL(mock_device(), OpenInternal(_));
  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  AddMockConfig(ConfigBuilder(/*configuration_value=*/2)
                    .AddInterface(/*interface_number=*/0,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/kSmartCardClass,
                                  /*subclass_code=*/0, /*protocol_code=*/0)
                    .AddEndpoint(/*interface_number=*/0,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/0x81,
                                 /*attributes=*/0x02,
                                 /*maximum_packet_size=*/64,
                                 /*polling_interval=*/0)
                    .Build());

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(2, _));
  {
    base::test::TestFuture<bool> future;
    device->SetConfiguration(/*value=*/2, future.GetCallback());
    EXPECT_TRUE(future.Get());
  }

  const mojom::UsbInterfaceInfo* config2_ccid_iface =
      mock_device().configurations()[0]->interfaces[0].get();
  ON_CALL(mock_handle(), FindInterfaceByEndpoint(_))
      .WillByDefault(testing::Return(config2_ccid_iface));

  EXPECT_CALL(mock_handle(), ClearHaltInternal(_, _, _))
      .WillOnce([](UsbTransferDirection, uint8_t,
                   UsbDeviceHandle::ResultCallback& callback) {
        std::move(callback).Run(true);
      });
  {
    base::test::TestFuture<bool> future;
    device->ClearHalt(UsbTransferDirection::INBOUND, /*endpoint_number=*/1,
                      future.GetCallback());
    EXPECT_TRUE(future.Get());
  }

  EXPECT_CALL(mock_handle(), Close());
}

TEST_F(USBDeviceImplTest, ClaimAndReleaseInterface) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  // Now add a mock interface #1.
  AddMockConfig(ConfigBuilder(1).AddInterface(1, 0, 1, 2, 3).Build());

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));

  {
    base::RunLoop loop;
    device->SetConfiguration(
        1, base::BindOnce(&ExpectResultAndThen, true, loop.QuitClosure()));
    loop.Run();
  }

  {
    // Try to claim an invalid interface and expect failure.
    base::RunLoop loop;
    device->ClaimInterface(
        2,
        base::BindLambdaForTesting([&](mojom::UsbClaimInterfaceResult result) {
          EXPECT_EQ(result, mojom::UsbClaimInterfaceResult::kFailure);
          loop.Quit();
        }));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), ClaimInterfaceInternal(1, _));

  {
    base::RunLoop loop;
    device->ClaimInterface(
        1,
        base::BindLambdaForTesting([&](mojom::UsbClaimInterfaceResult result) {
          EXPECT_EQ(result, mojom::UsbClaimInterfaceResult::kSuccess);
          loop.Quit();
        }));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), ReleaseInterfaceInternal(2, _));

  {
    // Releasing a non-existent interface should fail.
    base::RunLoop loop;
    device->ReleaseInterface(
        2, base::BindOnce(&ExpectResultAndThen, false, loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), ReleaseInterfaceInternal(1, _));

  {
    // Now this should release the claimed interface and close the handle.
    base::RunLoop loop;
    device->ReleaseInterface(
        1, base::BindOnce(&ExpectResultAndThen, true, loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), Close());
}

TEST_F(USBDeviceImplTest, ClaimProtectedInterface) {
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxyWithBlockedInterfaces(base::span_from_ref(uint8_t{2}));

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  // The second interface implements a class which has been blocked above.
  AddMockConfig(
      ConfigBuilder(/*configuration_value=*/1)
          .AddInterface(/*interface_number=*/0, /*alternate_setting=*/0,
                        /*class_code=*/1, /*subclass_code=*/0,
                        /*protocol_code=*/0)
          .AddInterface(/*interface_number=*/1, /*alternate_setting=*/0,
                        /*class_code=*/2, /*subclass_code=*/0,
                        /*protocol_code=*/0)
          .Build());

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));

  {
    base::RunLoop loop;
    device->SetConfiguration(
        1, base::BindOnce(&ExpectResultAndThen, true, loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), ClaimInterfaceInternal(0, _));

  {
    base::RunLoop loop;
    device->ClaimInterface(
        0,
        base::BindLambdaForTesting([&](mojom::UsbClaimInterfaceResult result) {
          EXPECT_EQ(result, mojom::UsbClaimInterfaceResult::kSuccess);
          loop.Quit();
        }));
    loop.Run();
  }

  {
    base::RunLoop loop;
    device->ClaimInterface(
        1,
        base::BindLambdaForTesting([&](mojom::UsbClaimInterfaceResult result) {
          EXPECT_EQ(result, mojom::UsbClaimInterfaceResult::kProtectedClass);
          loop.Quit();
        }));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), Close());
}

TEST_F(USBDeviceImplTest, ClaimInterfaceFailsDuringSetConfiguration) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  AddMockConfig(ConfigBuilder(1).AddInterface(0, 0, 1, 2, 3).Build());

  UsbDeviceHandle::ResultCallback saved_callback;
  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _))
      .WillOnce([&saved_callback](int value,
                                  UsbDeviceHandle::ResultCallback& callback) {
        saved_callback = std::move(callback);
      });

  // Initiate SetConfiguration but only save the callback without invoking it.
  base::test::TestFuture<bool> set_config_future;
  device->SetConfiguration(1, set_config_future.GetCallback());

  // Ensure the request has reached the service.
  base::RunLoop().RunUntilIdle();
  ASSERT_TRUE(saved_callback);

  // Immediately try to claim interface; should fail synchronously in service.
  base::test::TestFuture<mojom::UsbClaimInterfaceResult> claim_future;
  device->ClaimInterface(0, claim_future.GetCallback());
  EXPECT_EQ(claim_future.Get(), mojom::UsbClaimInterfaceResult::kFailure);

  // Now resolve the pending SetConfiguration.
  mock_device().ActiveConfigurationChanged(1);
  std::move(saved_callback).Run(true);
  EXPECT_TRUE(set_config_future.Get());

  // After SetConfiguration completes, claiming should succeed.
  EXPECT_CALL(mock_handle(), ClaimInterfaceInternal(0, _));
  base::test::TestFuture<mojom::UsbClaimInterfaceResult> claim_future2;
  device->ClaimInterface(0, claim_future2.GetCallback());
  EXPECT_EQ(claim_future2.Get(), mojom::UsbClaimInterfaceResult::kSuccess);

  EXPECT_CALL(mock_handle(), Close());
}

// Verify that ControlTransferIn requests are blocked and rejected as a bad
// message if a device configuration change is currently in progress.
TEST_F(USBDeviceImplTest, ControlTransferInBlockedDuringSetConfiguration) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> open_future;
  device->Open(open_future.GetCallback());
  EXPECT_TRUE(open_future.Get()->is_success());

  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/0,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .Build());

  base::test::TestFuture<UsbDeviceHandle::ResultCallback>
      set_configuration_future;
  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _))
      .WillOnce([&](int value, UsbDeviceHandle::ResultCallback& callback) {
        set_configuration_future.SetValue(std::move(callback));
      });

  // Initiate SetConfiguration but only save the callback without invoking it.
  device->SetConfiguration(1, base::NullCallback());

  // Ensure the request has reached the service.
  ASSERT_TRUE(set_configuration_future.Wait());

  // Immediately try to do a control transfer; should fail as a bad message.
  auto params = mojom::UsbControlTransferParams::New();
  params->type = mojom::UsbControlTransferType::STANDARD;
  params->recipient = mojom::UsbControlTransferRecipient::DEVICE;
  params->request = 0;
  params->value = 0;
  params->index = 0;

  base::test::TestFuture<mojom::UsbTransferStatus, base::span<const uint8_t>>
      transfer_future;
  device->ControlTransferIn(std::move(params), 8, 0,
                            transfer_future.GetCallback());
  EXPECT_EQ(transfer_future.Get<0>(),
            mojom::UsbTransferStatus::PERMISSION_DENIED);

  device.reset();
  WaitForDeviceClose();
}

// Verify that ControlTransferOut requests are blocked and rejected as a bad
// message if a device configuration change is currently in progress.
TEST_F(USBDeviceImplTest, ControlTransferOutBlockedDuringSetConfiguration) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> open_future;
  device->Open(open_future.GetCallback());
  EXPECT_TRUE(open_future.Get()->is_success());

  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/0,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .Build());

  base::test::TestFuture<UsbDeviceHandle::ResultCallback>
      set_configuration_future;
  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _))
      .WillOnce([&](int value, UsbDeviceHandle::ResultCallback& callback) {
        set_configuration_future.SetValue(std::move(callback));
      });

  // Initiate SetConfiguration but only save the callback without invoking it.
  device->SetConfiguration(1, base::NullCallback());

  // Ensure the request has reached the service.
  ASSERT_TRUE(set_configuration_future.Wait());

  // Immediately try to do a control transfer; should fail as a bad message.
  auto params = mojom::UsbControlTransferParams::New();
  params->type = mojom::UsbControlTransferType::STANDARD;
  params->recipient = mojom::UsbControlTransferRecipient::DEVICE;
  params->request = 0;
  params->value = 0;
  params->index = 0;

  base::test::TestFuture<mojom::UsbTransferStatus> transfer_future;
  std::vector<uint8_t> data = {1, 2, 3, 4};
  device->ControlTransferOut(std::move(params), data, 0,
                             transfer_future.GetCallback());
  EXPECT_EQ(transfer_future.Get(), mojom::UsbTransferStatus::PERMISSION_DENIED);

  device.reset();
  WaitForDeviceClose();
}

TEST_F(USBDeviceImplTest, ControlTransferInBlockedDuringReleaseInterface) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> open_future;
  device->Open(open_future.GetCallback());
  EXPECT_TRUE(open_future.Get()->is_success());

  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/1,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .Build());

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));

  base::test::TestFuture<bool> set_config_future;
  device->SetConfiguration(1, set_config_future.GetCallback());
  EXPECT_TRUE(set_config_future.Get());

  EXPECT_CALL(mock_handle(), ClaimInterfaceInternal(1, _));

  base::test::TestFuture<mojom::UsbClaimInterfaceResult> claim_interface_future;
  device->ClaimInterface(1, claim_interface_future.GetCallback());
  EXPECT_EQ(claim_interface_future.Get(),
            mojom::UsbClaimInterfaceResult::kSuccess);

  base::test::TestFuture<int, UsbDeviceHandle::ResultCallback>
      release_interface_future;
  EXPECT_CALL(mock_handle(), ReleaseInterfaceInternal(1, _))
      .WillOnce([&](int value, UsbDeviceHandle::ResultCallback& callback) {
        release_interface_future.SetValue(value, std::move(callback));
      });

  // Initiate ReleaseInterface but only save the callback without invoking it.
  device->ReleaseInterface(1, base::NullCallback());

  // Ensure the request has reached the service.
  ASSERT_TRUE(release_interface_future.Wait());

  // Immediately try to do a control transfer; should fail as a bad message.
  auto params = mojom::UsbControlTransferParams::New();
  params->type = mojom::UsbControlTransferType::STANDARD;
  params->recipient = mojom::UsbControlTransferRecipient::DEVICE;
  params->request = 0;
  params->value = 0;
  params->index = 0;

  base::test::TestFuture<mojom::UsbTransferStatus, base::span<const uint8_t>>
      transfer_future;
  device->ControlTransferIn(std::move(params), 8, 0,
                            transfer_future.GetCallback());
  EXPECT_EQ(transfer_future.Get<0>(),
            mojom::UsbTransferStatus::PERMISSION_DENIED);

  device.reset();
  WaitForDeviceClose();
}

TEST_F(USBDeviceImplTest,
       PipeClosureDuringSetConfigurationDoesNotLeakStateFlag) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> open_future;
  device->Open(open_future.GetCallback());
  EXPECT_TRUE(open_future.Get()->is_success());

  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/0,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .Build());

  base::test::TestFuture<UsbDeviceHandle::ResultCallback>
      set_configuration_future;
  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _))
      .WillOnce([&](int value, UsbDeviceHandle::ResultCallback& callback) {
        set_configuration_future.SetValue(std::move(callback));
      });

  // Initiate SetConfiguration but only save the callback without invoking it.
  device->SetConfiguration(1, base::NullCallback());

  // Ensure the request has reached the service.
  ASSERT_TRUE(set_configuration_future.Wait());

  // Simulate tab closure / pipe breakage!
  EXPECT_CALL(mock_handle(), Close());
  device.reset();

  // Wait until the device is marked closed in the browser.
  WaitForDeviceClose();

  // Now, invoke the postponed SetConfiguration callback (simulating the
  // hardware completing the request AFTER the tab was closed).
  mock_device().ActiveConfigurationChanged(1);
  std::move(set_configuration_future.Take()).Run(true);

  // Re-open the SAME device from a NEW connection (like a new tab/page).
  mojo::Remote<mojom::UsbDevice> new_device =
      GetNewMockDeviceProxyForExistingDevice();
  EXPECT_CALL(mock_device(), OpenInternal(_));

  base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> new_open_future;
  new_device->Open(new_open_future.GetCallback());
  EXPECT_TRUE(new_open_future.Get()->is_success());

  // Try to ClaimInterface(0) on this NEW connection.
  // If the state flag leaked, this will FAIL as a bad message and kill the
  // renderer! If it works, it calls mock_handle().ClaimInterfaceInternal and
  // succeeds!
  EXPECT_CALL(mock_handle(), ClaimInterfaceInternal(0, _));

  base::test::TestFuture<mojom::UsbClaimInterfaceResult> claim_interface_future;
  new_device->ClaimInterface(0, claim_interface_future.GetCallback());

  // It should SUCCEED and return kSuccess!
  EXPECT_EQ(claim_interface_future.Get(),
            mojom::UsbClaimInterfaceResult::kSuccess);

  // Clean up the new connection.
  EXPECT_CALL(mock_handle(), Close());
  new_device.reset();
  WaitForDeviceClose();
}

TEST_F(USBDeviceImplTest,
       DestructionOfUnrelatedDeviceImplDoesNotResetStateFlag) {
  mojo::Remote<mojom::UsbDevice> device1 = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> open_future;
  device1->Open(open_future.GetCallback());
  EXPECT_TRUE(open_future.Get()->is_success());

  base::test::TestFuture<UsbDeviceHandle::ResultCallback>
      set_configuration_future;
  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _))
      .WillOnce([&](int value, UsbDeviceHandle::ResultCallback& callback) {
        set_configuration_future.SetValue(std::move(callback));
      });

  // Initiate SetConfiguration on device1.
  device1->SetConfiguration(1, base::NullCallback());
  ASSERT_TRUE(set_configuration_future.Wait());

  // Confirm state_change_in_progress is true on mock_device.
  EXPECT_TRUE(mock_device().device_state_change_in_progress());

  // Create a second connection for the SAME device.
  mojo::Remote<mojom::UsbDevice> device2 =
      GetNewMockDeviceProxyForExistingDevice();

  // Destroy device2 (simulating tab closure for an unrelated connection).
  device2.reset();
  EXPECT_TRUE(base::test::RunUntil([&]() { return !device2.is_bound(); }));

  // The state_change_in_progress flag on mock_device MUST STILL BE TRUE!
  // (Because device1's SetConfiguration is still in progress).
  EXPECT_TRUE(mock_device().device_state_change_in_progress());

  // Finish device1's SetConfiguration.
  mock_device().ActiveConfigurationChanged(1);
  std::move(set_configuration_future.Take()).Run(true);

  // Now state_change_in_progress should be false.
  EXPECT_FALSE(mock_device().device_state_change_in_progress());

  EXPECT_CALL(mock_handle(), Close());
  device1.reset();
  WaitForDeviceClose();
}

TEST_F(USBDeviceImplTest, GenericTransferAllowedDuringReleaseOtherInterface) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> open_future;
  device->Open(open_future.GetCallback());
  EXPECT_TRUE(open_future.Get()->is_success());

  // Create config with two interfaces and endpoints.
  // Create configuration 1 with:
  // - Interface 1 (alt=0, class=1, subclass=2, protocol=3)
  //   - Endpoint 1 OUT (Bulk, 64-byte packets)
  //   - Endpoint 1 IN  (Bulk, 64-byte packets)
  // - Interface 2 (alt=0, class=1, subclass=2, protocol=3)
  //   - Endpoint 2 OUT (Bulk, 64-byte packets)
  //   - Endpoint 2 IN  (Bulk, 64-byte packets)
  auto config = ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/1,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .AddEndpoint(/*interface_number=*/1,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/1,
                                 /*attributes=*/2,
                                 /*maximum_packet_size=*/64,
                                 /*polling_interval=*/0)
                    .AddEndpoint(/*interface_number=*/1,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/1 | 0x80,
                                 /*attributes=*/2,
                                 /*maximum_packet_size=*/64,
                                 /*polling_interval=*/0)
                    .AddInterface(/*interface_number=*/2,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .AddEndpoint(/*interface_number=*/2,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/2,
                                 /*attributes=*/2,
                                 /*maximum_packet_size=*/64,
                                 /*polling_interval=*/0)
                    .AddEndpoint(/*interface_number=*/2,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/2 | 0x80,
                                 /*attributes=*/2,
                                 /*maximum_packet_size=*/64,
                                 /*polling_interval=*/0)
                    .Build();

  AddMockConfig(std::move(config));

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));

  base::test::TestFuture<bool> set_config_future;
  device->SetConfiguration(1, set_config_future.GetCallback());
  EXPECT_TRUE(set_config_future.Get());

  // Claim both interfaces.
  EXPECT_CALL(mock_handle(), ClaimInterfaceInternal(1, _));
  base::test::TestFuture<mojom::UsbClaimInterfaceResult>
      claim_interface_future1;
  device->ClaimInterface(1, claim_interface_future1.GetCallback());
  EXPECT_EQ(claim_interface_future1.Get(),
            mojom::UsbClaimInterfaceResult::kSuccess);

  EXPECT_CALL(mock_handle(), ClaimInterfaceInternal(2, _));
  base::test::TestFuture<mojom::UsbClaimInterfaceResult>
      claim_interface_future2;
  device->ClaimInterface(2, claim_interface_future2.GetCallback());
  EXPECT_EQ(claim_interface_future2.Get(),
            mojom::UsbClaimInterfaceResult::kSuccess);

  // Defer ReleaseInterface(1).
  base::test::TestFuture<int, UsbDeviceHandle::ResultCallback>
      release_interface_future;
  EXPECT_CALL(mock_handle(), ReleaseInterfaceInternal(1, _))
      .WillOnce([&](int value, UsbDeviceHandle::ResultCallback& callback) {
        release_interface_future.SetValue(value, std::move(callback));
      });

  // Initiate ReleaseInterface but only save the callback without invoking it.
  device->ReleaseInterface(1, base::NullCallback());

  // Ensure the request has reached the service.
  ASSERT_TRUE(release_interface_future.Wait());

  // While interface 1 is releasing:
  // 1. GenericTransfer to interface 2 (endpoint 2) should be ALLOWED.
  // 2. GenericTransfer to interface 1 (endpoint 1) should be BLOCKED.

  // Test 1: Transfer to interface 2 (allowed).
  // We expect it to reach the mock handle.
  EXPECT_CALL(
      mock_handle(),
      GenericTransferInternal(UsbTransferDirection::INBOUND, 2 | 0x80, _, _, _))
      .WillOnce([](mojom::UsbTransferDirection direction, uint8_t endpoint,
                   scoped_refptr<base::RefCountedBytes> buffer,
                   unsigned int timeout,
                   UsbDeviceHandle::TransferCallback& callback) {
        std::move(callback).Run(mojom::UsbTransferStatus::COMPLETED, buffer, 0);
      });

  {
    mojom::UsbTransferStatus actual_status;
    base::RunLoop loop;
    device->GenericTransferIn(
        2, 64, 0,
        base::BindLambdaForTesting([&](mojom::UsbTransferStatus status,
                                       base::span<const uint8_t> data) {
          actual_status = status;
          loop.Quit();
        }));
    loop.Run();
    EXPECT_EQ(actual_status, mojom::UsbTransferStatus::COMPLETED);
  }

  // Test 2: Transfer to interface 1 (blocked).
  // It should fail as a bad message and NOT reach the mock handle.
  base::test::TestFuture<mojom::UsbTransferStatus, base::span<const uint8_t>>
      transfer_future;
  device->GenericTransferIn(1, 64, 0, transfer_future.GetCallback());
  EXPECT_EQ(transfer_future.Get<0>(),
            mojom::UsbTransferStatus::PERMISSION_DENIED);

  device.reset();
  WaitForDeviceClose();
}

TEST_F(USBDeviceImplTest, ClearHaltBlockedDuringReleaseInterface) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> open_future;
  device->Open(open_future.GetCallback());
  EXPECT_TRUE(open_future.Get()->is_success());

  // Create config with Interface 1 and endpoint 1.
  // Create configuration 1 with:
  // - Interface 1 (alt=0, class=1, subclass=2, protocol=3)
  //   - Endpoint 1 IN (Bulk, 64-byte packets)
  auto config = ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/1,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .AddEndpoint(/*interface_number=*/1,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/1 | 0x80,
                                 /*attributes=*/2,
                                 /*maximum_packet_size=*/64,
                                 /*polling_interval=*/0)
                    .Build();
  AddMockConfig(std::move(config));

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));
  base::test::TestFuture<bool> set_config_future;
  device->SetConfiguration(1, set_config_future.GetCallback());
  EXPECT_TRUE(set_config_future.Get());

  EXPECT_CALL(mock_handle(), ClaimInterfaceInternal(1, _));
  base::test::TestFuture<mojom::UsbClaimInterfaceResult> claim_interface_future;
  device->ClaimInterface(1, claim_interface_future.GetCallback());
  EXPECT_EQ(claim_interface_future.Get(),
            mojom::UsbClaimInterfaceResult::kSuccess);

  // Defer ReleaseInterface(1).
  base::test::TestFuture<int, UsbDeviceHandle::ResultCallback>
      release_interface_future;
  EXPECT_CALL(mock_handle(), ReleaseInterfaceInternal(1, _))
      .WillOnce([&](int value, UsbDeviceHandle::ResultCallback& callback) {
        release_interface_future.SetValue(value, std::move(callback));
      });

  // Initiate ReleaseInterface but only save the callback without invoking it.
  device->ReleaseInterface(1, base::NullCallback());

  // Ensure the request has reached the service.
  ASSERT_TRUE(release_interface_future.Wait());

  // While releasing interface 1, ClearHalt to endpoint 1 (IN) should be
  // blocked.
  EXPECT_CALL(mock_handle(), ClearHaltInternal(_, _, _)).Times(0);

  base::test::TestFuture<bool> clear_halt_future;
  device->ClearHalt(UsbTransferDirection::INBOUND, 1,
                    clear_halt_future.GetCallback());
  EXPECT_FALSE(clear_halt_future.Get());

  // Clean up.
  auto [value, callback] = release_interface_future.Take();
  std::move(callback).Run(true);

  device.reset();
  WaitForDeviceClose();
}

TEST_F(USBDeviceImplTest, ClaimInterfaceAllowedWhileClaimingOtherInterface) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> open_future;
  device->Open(open_future.GetCallback());
  EXPECT_TRUE(open_future.Get()->is_success());

  // Config: Interface 1 (alt 0, class 1) and Interface 2 (alt 0, class 1).
  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/1,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .AddInterface(/*interface_number=*/2,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .Build());

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));

  base::test::TestFuture<bool> set_config_future;
  device->SetConfiguration(1, set_config_future.GetCallback());
  EXPECT_TRUE(set_config_future.Get());

  // Defer ClaimInterface(1).
  base::test::TestFuture<int, UsbDeviceHandle::ResultCallback>
      claim_interface_future1;
  EXPECT_CALL(mock_handle(), ClaimInterfaceInternal(1, _))
      .WillOnce([&](int value, UsbDeviceHandle::ResultCallback& callback) {
        claim_interface_future1.SetValue(value, std::move(callback));
      });

  device->ClaimInterface(1, base::NullCallback());
  ASSERT_TRUE(claim_interface_future1.Wait());

  // While interface 1 is claiming:
  // 1. ClaimInterface(2) should be ALLOWED (reaches mock handle).
  // 2. ClaimInterface(1) should be BLOCKED (bad message).

  // Test 1: Claim interface 2 (allowed).
  base::test::TestFuture<int, UsbDeviceHandle::ResultCallback>
      claim_interface_future2;
  EXPECT_CALL(mock_handle(), ClaimInterfaceInternal(2, _))
      .WillOnce([&](int value, UsbDeviceHandle::ResultCallback& callback) {
        claim_interface_future2.SetValue(value, std::move(callback));
      });

  device->ClaimInterface(2, base::NullCallback());
  ASSERT_TRUE(claim_interface_future2.Wait());

  // Test 2: Claim interface 1 again (blocked).
  base::test::TestFuture<mojom::UsbClaimInterfaceResult>
      claim_interface_future3;
  device->ClaimInterface(1, claim_interface_future3.GetCallback());
  EXPECT_EQ(claim_interface_future3.Get(),
            mojom::UsbClaimInterfaceResult::kFailure);

  device.reset();
  WaitForDeviceClose();
}

TEST_F(USBDeviceImplTest, ClaimInterfaceFailsDuringSetConfigurationMultiPipe) {
  mojo::Remote<mojom::UsbDevice> device1 = GetMockDeviceProxy();

  // Create a second DeviceImpl pointing to the SAME mock UsbDevice to mimic
  // dual Mojo pipes created from a compromised renderer pointing to the same
  // physical device. We cannot use GetMockDeviceProxy() here as it would
  // recreate and overwrite the mock device instance.
  mojo::Remote<mojom::UsbDevice> device2;
  DeviceImpl::Create(scoped_refptr<device::UsbDevice>(&mock_device()),
                     device2.BindNewPipeAndPassReceiver(),
                     /*client=*/mojo::NullRemote(),
                     /*blocked_interface_classes=*/{},
                     /*allow_security_key_requests=*/false,
                     /*allow_unrestricted_access=*/false);

  EXPECT_CALL(mock_device(), OpenInternal(_)).Times(2);

  // Open the device via both pipes.
  base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> open_future1;
  device1->Open(open_future1.GetCallback());
  EXPECT_TRUE(open_future1.Get()->is_success());
  base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> open_future2;
  device2->Open(open_future2.GetCallback());
  EXPECT_TRUE(open_future2.Get()->is_success());

  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/0,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .Build());

  base::test::TestFuture<UsbDeviceHandle::ResultCallback>
      set_config_callback_future;
  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _))
      .WillOnce([&set_config_callback_future](
                    int value, UsbDeviceHandle::ResultCallback& callback) {
        set_config_callback_future.SetValue(std::move(callback));
      });

  // Initiate SetConfiguration via device1.
  base::test::TestFuture<bool> set_config_future;
  device1->SetConfiguration(1, set_config_future.GetCallback());

  // Ensure the request has reached the service and retrieve the callback.
  UsbDeviceHandle::ResultCallback saved_callback =
      set_config_callback_future.Take();
  ASSERT_TRUE(saved_callback);

  // Immediately try to claim interface via device2; should fail
  // synchronously in service.
  base::test::TestFuture<mojom::UsbClaimInterfaceResult> claim_future;
  device2->ClaimInterface(0, claim_future.GetCallback());
  EXPECT_EQ(claim_future.Get(), mojom::UsbClaimInterfaceResult::kFailure);

  // Now resolve the pending SetConfiguration.
  mock_device().ActiveConfigurationChanged(1);
  std::move(saved_callback).Run(true);
  EXPECT_TRUE(set_config_future.Get());

  // After SetConfiguration completes, claiming on device2 should succeed.
  EXPECT_CALL(mock_handle(), ClaimInterfaceInternal(0, _));
  base::test::TestFuture<mojom::UsbClaimInterfaceResult> claim_future2;
  device2->ClaimInterface(0, claim_future2.GetCallback());
  EXPECT_EQ(claim_future2.Get(), mojom::UsbClaimInterfaceResult::kSuccess);

  EXPECT_CALL(mock_handle(), Close()).Times(2);
}

// Verify that concurrent SetConfiguration calls are blocked and rejected
// with a bad message while an asynchronous ClaimInterface is in progress.
TEST_F(USBDeviceImplTest, SetConfigurationBlockedDuringClaimInterface) {
  // Smart Card class (0x0B) is blocklisted for WebUSB.
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxyWithBlockedInterfaces(
          base::span_from_ref(uint8_t{0x0B}));

  EXPECT_CALL(mock_device(), OpenInternal(_));
  base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> open_future;
  device->Open(open_future.GetCallback());
  EXPECT_TRUE(open_future.Get()->is_success());

  // Multi-configuration device:
  //   config 1, interface 0 = vendor-specific (0xFF) -> NOT blocked
  //   config 2, interface 0 = Smart Card     (0x0B) -> BLOCKED
  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/0,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/0xFF, /*subclass_code=*/0,
                                  /*protocol_code=*/0)
                    .Build());
  AddMockConfig(ConfigBuilder(/*configuration_value=*/2)
                    .AddInterface(/*interface_number=*/0,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/0x0B, /*subclass_code=*/0,
                                  /*protocol_code=*/0)
                    .Build());

  // Device boots in config 1.
  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));
  base::test::TestFuture<bool> set_config_future1;
  device->SetConfiguration(1, set_config_future1.GetCallback());
  EXPECT_TRUE(set_config_future1.Get());

  // --- Step 1 -------------------------------------------------------------
  // Renderer sends ClaimInterface(0). DeviceImpl::ClaimInterface checks
  // if state changes are in progress for the device or this interface
  // (false -> passes), validates the blocklist
  // against CONFIG 1 (0xFF -> allowed), and forwards to the device handle.
  // On ChromeOS / Android the handle posts an async DetachInterface hop before
  // the real CLAIMINTERFACE ioctl; we model that by stashing the callback.
  base::test::TestFuture<int, UsbDeviceHandle::ResultCallback>
      claim_interface_future;
  EXPECT_CALL(mock_handle(), ClaimInterfaceInternal(0, _))
      .WillOnce([&](int value, UsbDeviceHandle::ResultCallback& callback) {
        claim_interface_future.SetValue(value, std::move(callback));
      });

  device->ClaimInterface(0, base::NullCallback());
  // Reaching the handle proves the blocklist check (against config 1) passed.
  ASSERT_TRUE(claim_interface_future.Wait());

  // --- Step 2 -------------------------------------------------------------
  // Renderer immediately sends SetConfiguration(2) on the same pipe.
  // DeviceImpl::ClaimInterface SETS the in-progress flag, so SetConfiguration's
  // guard at device_impl.cc:384 sees `true` and rejects it as a bad message.
  base::test::TestFuture<bool> set_config_future;
  device->SetConfiguration(2, set_config_future.GetCallback());
  EXPECT_FALSE(set_config_future.Get());

  device.reset();
  WaitForDeviceClose();
}

TEST_F(USBDeviceImplTest, SetInterfaceAlternateSetting) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  AddMockConfig(ConfigBuilder(1)
                    .AddInterface(1, 0, 1, 2, 3)
                    .AddInterface(1, 42, 1, 2, 3)
                    .AddInterface(2, 0, 1, 2, 3)
                    .Build());

  // The device must be configured because SetInterfaceAlternateSetting now
  // retrieves the active configuration to validate the interface class code.
  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));

  {
    base::test::TestFuture<bool> future;
    device->SetConfiguration(1, future.GetCallback());
    EXPECT_TRUE(future.Get());
  }

  EXPECT_CALL(mock_handle(), SetInterfaceAlternateSettingInternal(1, 42, _));

  {
    base::test::TestFuture<bool> future;
    device->SetInterfaceAlternateSetting(1, 42, future.GetCallback());
    EXPECT_TRUE(future.Get());
  }

  EXPECT_CALL(mock_handle(), SetInterfaceAlternateSettingInternal(1, 100, _))
      .Times(0);

  {
    base::test::TestFuture<bool> future;
    device->SetInterfaceAlternateSetting(1, 100, future.GetCallback());
    EXPECT_FALSE(future.Get());
  }

  EXPECT_CALL(mock_handle(), Close());
}

TEST_F(USBDeviceImplTest, SetInterfaceAlternateSettingProtectedClassBypass) {
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxyWithBlockedInterfaces(base::span_from_ref(uint8_t{3}));

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  AddMockConfig(
      ConfigBuilder(/*configuration_value=*/1)
          .AddInterface(/*interface_number=*/0, /*alternate_setting=*/0,
                        /*class_code=*/0xFF, /*subclass_code=*/0,
                        /*protocol_code=*/0)
          .AddInterface(/*interface_number=*/1, /*alternate_setting=*/0,
                        /*class_code=*/3, /*subclass_code=*/0,
                        /*protocol_code=*/0)
          .AddInterface(/*interface_number=*/1, /*alternate_setting=*/1,
                        /*class_code=*/3, /*subclass_code=*/0,
                        /*protocol_code=*/0)
          .Build());

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));

  {
    base::test::TestFuture<bool> future;
    device->SetConfiguration(1, future.GetCallback());
    EXPECT_TRUE(future.Get());
  }

  EXPECT_CALL(mock_handle(), ClaimInterfaceInternal(1, _)).Times(0);

  {
    base::test::TestFuture<mojom::UsbClaimInterfaceResult> future;
    device->ClaimInterface(1, future.GetCallback());
    EXPECT_EQ(future.Get(), mojom::UsbClaimInterfaceResult::kProtectedClass);
  }

  EXPECT_CALL(mock_handle(), SetInterfaceAlternateSettingInternal(1, 1, _))
      .Times(0);

  {
    base::test::TestFuture<bool> future;
    device->SetInterfaceAlternateSetting(1, 1, future.GetCallback());
    EXPECT_FALSE(future.Get());
  }

  EXPECT_CALL(mock_handle(), Close());
}

// Verify that standard read/get requests (e.g., GET_DESCRIPTOR) are
// successfully permitted for STANDARD control transfers.
TEST_F(USBDeviceImplTest, ControlTransferStandardReadAllowed) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  AddMockConfig(ConfigBuilder(1).AddInterface(7, 0, 1, 2, 3).Build());

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));

  {
    base::RunLoop loop;
    device->SetConfiguration(
        1, base::BindOnce(&ExpectResultAndThen, true, loop.QuitClosure()));
    loop.Run();
  }

  std::vector<uint8_t> fake_data;
  fake_data.push_back(41);
  fake_data.push_back(42);
  fake_data.push_back(43);

  AddMockInboundData(fake_data);

  EXPECT_CALL(mock_handle(),
              ControlTransferInternal(UsbTransferDirection::INBOUND,
                                      UsbControlTransferType::STANDARD,
                                      UsbControlTransferRecipient::DEVICE, 6, 6,
                                      7, _, 0, _));

  {
    auto params = mojom::UsbControlTransferParams::New();
    params->type = UsbControlTransferType::STANDARD;
    params->recipient = UsbControlTransferRecipient::DEVICE;
    params->request = 6;
    params->value = 6;
    params->index = 7;
    base::RunLoop loop;
    device->ControlTransferIn(
        std::move(params), static_cast<uint32_t>(fake_data.size()), 0,
        base::BindOnce(&ExpectTransferInAndThen,
                       mojom::UsbTransferStatus::COMPLETED, fake_data,
                       loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), Close());
}

// Verify that standard modifying/write requests (e.g., SET_CONFIGURATION) are
// strictly blocked with PERMISSION_DENIED for STANDARD control transfers.
TEST_F(USBDeviceImplTest, ControlTransferStandardWriteBlocked) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
    EXPECT_FALSE(mock_handle().allow_unrestricted_detach());
  }

  std::vector<uint8_t> fake_data = {1, 2, 3};

  {
    // A STANDARD outbound request (e.g., SET_CONFIGURATION 9) should be
    // blocked.
    auto params = mojom::UsbControlTransferParams::New();
    params->type = UsbControlTransferType::STANDARD;
    params->recipient = UsbControlTransferRecipient::DEVICE;
    params->request = 9;
    params->value = 1;
    params->index = 0;
    base::RunLoop loop;
    device->ControlTransferOut(
        std::move(params), fake_data, 0,
        base::BindOnce(&ExpectTransferStatusAndThen,
                       mojom::UsbTransferStatus::PERMISSION_DENIED,
                       loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), Close());
}

TEST_F(USBDeviceImplTest, ControlTransferStandardWriteAllowedWithBypass) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy(
      /*vendor_id=*/0x1234, /*product_id=*/0x5678,
      /*manufacturer=*/"ACME", /*product=*/"Frobinator",
      /*serial=*/"ABCDEF",
      /*blocked_interface_classes=*/{},
      /*allow_security_key_requests=*/false,
      /*client=*/mojo::NullRemote(),
      /*allow_unrestricted_access=*/true);

  EXPECT_CALL(mock_device(), OpenInternal(/*callback=*/_));

  base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> open_future;
  device->Open(open_future.GetCallback());
  EXPECT_TRUE(open_future.Get()->is_success());
  EXPECT_TRUE(mock_handle().allow_unrestricted_detach());

  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/7,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .Build());
  EXPECT_CALL(mock_handle(), SetConfigurationInternal(/*configuration_value=*/1,
                                                      /*callback=*/_));
  base::test::TestFuture<bool> set_config_future;
  device->SetConfiguration(/*configuration_value=*/1,
                           set_config_future.GetCallback());
  EXPECT_TRUE(set_config_future.Get());

  std::vector<uint8_t> fake_data = {1, 2, 3};

  auto params = mojom::UsbControlTransferParams::New();
  params->type = UsbControlTransferType::STANDARD;
  params->recipient = UsbControlTransferRecipient::DEVICE;
  // Request 9 is SetConfiguration (kUsbRequestSetConfiguration). In WebUSB, all
  // OUTBOUND standard requests and all non-allowlisted standard requests are
  // blocked. Setting allow_unrestricted_access to true bypasses this allowlist
  // entirely, permitting the request to go through.
  params->request = 9; /*kUsbRequestSetConfiguration*/
  params->value = 1;
  params->index = 0;

  EXPECT_CALL(mock_handle(),
              ControlTransferInternal(
                  /*direction=*/UsbTransferDirection::OUTBOUND,
                  /*request_type=*/UsbControlTransferType::STANDARD,
                  /*recipient=*/UsbControlTransferRecipient::DEVICE,
                  /*request=*/9 /*kUsbRequestSetConfiguration*/,
                  /*value=*/1, /*index=*/0, /*buffer=*/_, /*timeout=*/_,
                  /*callback=*/_))
      .WillOnce([](UsbTransferDirection direction,
                   UsbControlTransferType request_type,
                   UsbControlTransferRecipient recipient, uint8_t request,
                   uint16_t value, uint16_t index,
                   scoped_refptr<base::RefCountedBytes> buffer,
                   unsigned int timeout,
                   UsbDeviceHandle::TransferCallback& callback) {
        std::move(callback).Run(UsbTransferStatus::COMPLETED, buffer,
                                buffer->size());
      });

  base::test::TestFuture<mojom::UsbTransferStatus> transfer_out_future;
  device->ControlTransferOut(std::move(params), fake_data, /*timeout=*/0,
                             transfer_out_future.GetCallback());
  EXPECT_EQ(mojom::UsbTransferStatus::COMPLETED, transfer_out_future.Get());

  EXPECT_CALL(mock_handle(), Close());
}

// Verify that allowed standard requests (such as GET_DESCRIPTOR) are only
// permitted when the transfer direction is correctly set to INBOUND. OUTBOUND
// standard transfers are blocked with PERMISSION_DENIED.
TEST_F(USBDeviceImplTest, ControlTransferOut_StandardGetRequests_Blocked) {
  // Mark HID (class 3) as a blocked/protected interface class to prove the
  // allowlist branch returns before the protected-class check.
  constexpr uint8_t kHidClass = 0x03;
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxyWithBlockedInterfaces(base::span_from_ref(kHidClass));

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  // Interface #2 is HID (class 3) -- a protected/blocked class.
  constexpr uint8_t kHidInterfaceNumber = 2;
  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(kHidInterfaceNumber, /*alternate_setting=*/0,
                                  kHidClass, /*subclass=*/0, /*protocol=*/0)
                    .Build());

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));
  {
    base::test::TestFuture<bool> future;
    device->SetConfiguration(1, future.GetCallback());
    EXPECT_TRUE(future.Get());
  }

  // Arbitrary attacker-controlled host->device data stage.
  const std::vector<uint8_t> payload = {0xDE, 0xAD, 0xBE, 0xEF,
                                        0xCA, 0xFE, 0xBA, 0xBE};

  // The five IN-only standard requests permitted by the allowlist.
  constexpr uint8_t kGetStatus = 0x00;
  constexpr uint8_t kGetDescriptor = 0x06;
  constexpr uint8_t kGetConfiguration = 0x08;
  constexpr uint8_t kGetInterface = 0x0A;
  constexpr uint8_t kSynchFrame = 0x0C;

  for (uint8_t request : {kGetStatus, kGetDescriptor, kGetConfiguration,
                          kGetInterface, kSynchFrame}) {
    // Report the active request ID in gtest traces if any assertions fail
    // during this loop iteration.
    SCOPED_TRACE(base::StringPrintf("bRequest=0x%02x", request));

    auto params = mojom::UsbControlTransferParams::New();
    params->type = UsbControlTransferType::STANDARD;
    params->recipient = UsbControlTransferRecipient::DEVICE;
    params->request = request;
    params->value = 0;
    params->index = kHidInterfaceNumber;

    base::test::TestFuture<mojom::UsbTransferStatus> future;
    // Mimic the WebUSB abuse scenario where a website calls
    // controlTransferOut() (forcing OUTBOUND direction and carrying an
    // arbitrary payload) but specifies a standard read-only (IN-only) request
    // ID.
    device->ControlTransferOut(std::move(params), payload, /*timeout=*/0,
                               future.GetCallback());
    EXPECT_EQ(future.Get(), mojom::UsbTransferStatus::PERMISSION_DENIED);
  }

  EXPECT_CALL(mock_handle(), Close());
}

// Verify that when kWebUsbEnforceStandardRequestAllowlist is disabled, standard
// modifying/write requests (e.g., SET_CONFIGURATION) fall back to legacy
// behavior and are allowed.
TEST_F(USBDeviceImplTest, ControlTransferLegacyStandardWriteAllowed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kWebUsbEnforceStandardRequestAllowlist);

  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  AddMockConfig(ConfigBuilder(1).AddInterface(7, 0, 1, 2, 3).Build());

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));

  {
    base::RunLoop loop;
    device->SetConfiguration(
        1, base::BindOnce(&ExpectResultAndThen, true, loop.QuitClosure()));
    loop.Run();
  }

  std::vector<uint8_t> fake_data = {1, 2, 3};
  AddMockOutboundData(fake_data);

  EXPECT_CALL(mock_handle(),
              ControlTransferInternal(UsbTransferDirection::OUTBOUND,
                                      UsbControlTransferType::STANDARD,
                                      UsbControlTransferRecipient::DEVICE, 9, 1,
                                      0, _, 0, _));

  {
    auto params = mojom::UsbControlTransferParams::New();
    params->type = UsbControlTransferType::STANDARD;
    params->recipient = UsbControlTransferRecipient::DEVICE;
    params->request = 9;
    params->value = 1;
    params->index = 0;
    base::RunLoop loop;
    device->ControlTransferOut(
        std::move(params), fake_data, 0,
        base::BindOnce(&ExpectTransferStatusAndThen,
                       mojom::UsbTransferStatus::COMPLETED,
                       loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), Close());
}

// Test control transfers to an interface with a protected class should be
// blocked for VENDOR or CLASS types.
TEST_F(USBDeviceImplTest, ControlTransferProtectedClassBlock) {
  // Block interface class 2.
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxyWithBlockedInterfaces(base::span_from_ref(uint8_t{2}));

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  // Interface 7 has class 2 (blocked).
  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/7,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/2, /*subclass_code=*/0,
                                  /*protocol_code=*/0)
                    .Build());

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));

  {
    base::RunLoop loop;
    device->SetConfiguration(
        1, base::BindOnce(&ExpectResultAndThen, true, loop.QuitClosure()));
    loop.Run();
  }

  {
    // A VENDOR request to the INTERFACE with index 7 (targeting the blocked
    // interface) should be blocked.
    auto params = mojom::UsbControlTransferParams::New();
    params->type = UsbControlTransferType::VENDOR;
    params->recipient = UsbControlTransferRecipient::INTERFACE;
    params->request = 5;
    params->value = 6;
    params->index = 7;
    base::RunLoop loop;
    device->ControlTransferIn(
        std::move(params), 8, 0,
        base::BindOnce(&ExpectTransferInAndThen,
                       mojom::UsbTransferStatus::PERMISSION_DENIED,
                       std::vector<uint8_t>(), loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), Close());
}

TEST_F(USBDeviceImplTest, VendorControlTransferToDevice) {
  // Block interface class 2.
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxyWithBlockedInterfaces(base::span_from_ref(uint8_t{2}));

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  // Interface 1 has class 2 (blocked).
  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/1,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/2, /*subclass_code=*/0,
                                  /*protocol_code=*/0)
                    .Build());

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));

  {
    base::RunLoop loop;
    device->SetConfiguration(
        1, base::BindOnce(&ExpectResultAndThen, true, loop.QuitClosure()));
    loop.Run();
  }

  {
    // A VENDOR request to the DEVICE with index 1 (AOA pattern) should be
    // ALLOWED. Even though index 1 matches the interface number of a protected
    // class, for VENDOR requests the index is vendor-defined and does not
    // necessarily identify an interface.
    std::vector<uint8_t> fake_data = {1, 2, 3};
    AddMockInboundData(fake_data);

    EXPECT_CALL(mock_handle(),
                ControlTransferInternal(UsbTransferDirection::INBOUND,
                                        UsbControlTransferType::VENDOR,
                                        UsbControlTransferRecipient::DEVICE, 52,
                                        0, 1, _, 0, _));

    auto params = mojom::UsbControlTransferParams::New();
    params->type = UsbControlTransferType::VENDOR;
    params->recipient = UsbControlTransferRecipient::DEVICE;
    params->request = 52;
    params->value = 0;
    params->index = 1;
    base::RunLoop loop;
    device->ControlTransferIn(
        std::move(params), static_cast<uint32_t>(fake_data.size()), 0,
        base::BindOnce(&ExpectTransferInAndThen,
                       mojom::UsbTransferStatus::COMPLETED, fake_data,
                       loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), Close());
}

TEST_F(USBDeviceImplTest, ClassControlTransferBlockedIfProtected) {
  // Block interface class 2.
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxyWithBlockedInterfaces(base::span_from_ref(uint8_t{2}));

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  // Interface 0 has class 3 (allowed).
  // Interface 1 has class 2 (blocked).
  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/0,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/3, /*subclass_code=*/0,
                                  /*protocol_code=*/0)
                    .AddInterface(/*interface_number=*/1,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/2, /*subclass_code=*/0,
                                  /*protocol_code=*/0)
                    .Build());

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));

  {
    base::test::TestFuture<bool> future;
    device->SetConfiguration(1, future.GetCallback());
    EXPECT_TRUE(future.Get());
  }

  // Recipient: DEVICE
  // Case 1: Invalid index (0xFF).
  {
    auto params = mojom::UsbControlTransferParams::New();
    params->type = UsbControlTransferType::CLASS;
    params->recipient = UsbControlTransferRecipient::DEVICE;
    params->request = 5;
    params->value = 6;
    params->index = 0xFF;  // Does not exist

    std::vector<uint8_t> fake_data = {1, 2, 3};
    AddMockInboundData(fake_data);

    base::test::TestFuture<mojom::UsbTransferStatus, base::span<const uint8_t>>
        transfer_future;
    device->ControlTransferIn(std::move(params),
                              static_cast<uint32_t>(fake_data.size()), 0,
                              transfer_future.GetCallback());
    EXPECT_EQ(mojom::UsbTransferStatus::PERMISSION_DENIED,
              transfer_future.Get<0>());
    EXPECT_TRUE(transfer_future.Get<1>().empty());
  }

  // Recipient: DEVICE
  // Case 2: Valid index pointing to non-protected interface (0).
  {
    auto params = mojom::UsbControlTransferParams::New();
    params->type = UsbControlTransferType::CLASS;
    params->recipient = UsbControlTransferRecipient::DEVICE;
    params->request = 5;
    params->value = 6;
    params->index = 0;  // Valid interface 0 (non-protected)

    std::vector<uint8_t> fake_data = {1, 2, 3};
    AddMockInboundData(fake_data);

    base::test::TestFuture<mojom::UsbTransferStatus, base::span<const uint8_t>>
        transfer_future;
    device->ControlTransferIn(std::move(params),
                              static_cast<uint32_t>(fake_data.size()), 0,
                              transfer_future.GetCallback());
    EXPECT_EQ(mojom::UsbTransferStatus::PERMISSION_DENIED,
              transfer_future.Get<0>());
    EXPECT_TRUE(transfer_future.Get<1>().empty());
  }

  // Recipient: OTHER
  // Case 1: Invalid index (0xFF).
  {
    auto params = mojom::UsbControlTransferParams::New();
    params->type = UsbControlTransferType::CLASS;
    params->recipient = UsbControlTransferRecipient::OTHER;
    params->request = 5;
    params->value = 6;
    params->index = 0xFF;  // Does not exist

    std::vector<uint8_t> fake_data = {1, 2, 3};
    AddMockInboundData(fake_data);

    base::test::TestFuture<mojom::UsbTransferStatus, base::span<const uint8_t>>
        transfer_future;
    device->ControlTransferIn(std::move(params),
                              static_cast<uint32_t>(fake_data.size()), 0,
                              transfer_future.GetCallback());
    EXPECT_EQ(mojom::UsbTransferStatus::PERMISSION_DENIED,
              transfer_future.Get<0>());
    EXPECT_TRUE(transfer_future.Get<1>().empty());
  }

  // Recipient: OTHER
  // Case 2: Valid index pointing to non-protected interface (0).
  {
    auto params = mojom::UsbControlTransferParams::New();
    params->type = UsbControlTransferType::CLASS;
    params->recipient = UsbControlTransferRecipient::OTHER;
    params->request = 5;
    params->value = 6;
    params->index = 0;  // Valid interface 0 (non-protected)

    std::vector<uint8_t> fake_data = {1, 2, 3};
    AddMockInboundData(fake_data);

    base::test::TestFuture<mojom::UsbTransferStatus, base::span<const uint8_t>>
        transfer_future;
    device->ControlTransferIn(std::move(params),
                              static_cast<uint32_t>(fake_data.size()), 0,
                              transfer_future.GetCallback());
    EXPECT_EQ(mojom::UsbTransferStatus::PERMISSION_DENIED,
              transfer_future.Get<0>());
    EXPECT_TRUE(transfer_future.Get<1>().empty());
  }

  EXPECT_CALL(mock_handle(), Close());
}

TEST_F(USBDeviceImplTest,
       ClassControlTransferToDeviceWithoutProtectedInterface) {
  // Block interface class 2 (but device won't have it).
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxyWithBlockedInterfaces(base::span_from_ref(uint8_t{2}));

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  // Interface 1 has class 3 (NOT blocked).
  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/1,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/3, /*subclass_code=*/0,
                                  /*protocol_code=*/0)
                    .Build());

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));

  {
    base::test::TestFuture<bool> future;
    device->SetConfiguration(1, future.GetCallback());
    EXPECT_TRUE(future.Get());
  }

  {
    // A CLASS request to the DEVICE with index 0xFF (not matching any
    // interface) should be ALLOWED because the device has no protected
    // interfaces.
    std::vector<uint8_t> fake_data = {1, 2, 3};
    AddMockInboundData(fake_data);

    EXPECT_CALL(mock_handle(),
                ControlTransferInternal(UsbTransferDirection::INBOUND,
                                        UsbControlTransferType::CLASS,
                                        UsbControlTransferRecipient::DEVICE, 5,
                                        6, 0xFF, _, 0, _));

    auto params = mojom::UsbControlTransferParams::New();
    params->type = UsbControlTransferType::CLASS;
    params->recipient = UsbControlTransferRecipient::DEVICE;
    params->request = 5;
    params->value = 6;
    params->index = 0xFF;  // Does not exist

    base::RunLoop loop;
    device->ControlTransferIn(
        std::move(params), static_cast<uint32_t>(fake_data.size()), 0,
        base::BindOnce(&ExpectTransferInAndThen,
                       mojom::UsbTransferStatus::COMPLETED, fake_data,
                       loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), Close());
}

TEST_F(USBDeviceImplTest, ControlTransferProtectedClassBlockDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kWebUsbProtectedClassControlTransferBlock);

  // Block interface class 2.
  mojo::Remote<mojom::UsbDevice> device =
      GetMockDeviceProxyWithBlockedInterfaces(base::span_from_ref(uint8_t{2}));

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  // Interface 7 has class 2 (blocked).
  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/7,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/2, /*subclass_code=*/0,
                                  /*protocol_code=*/0)
                    .Build());

  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));

  {
    base::RunLoop loop;
    device->SetConfiguration(
        1, base::BindOnce(&ExpectResultAndThen, true, loop.QuitClosure()));
    loop.Run();
  }

  {
    // A VENDOR request to the DEVICE with index 7 targeting the blocked
    // interface should be ALLOWED because
    // `kWebUsbProtectedClassControlTransferBlock` is disabled.
    std::vector<uint8_t> fake_data = {1, 2, 3};
    AddMockInboundData(fake_data);

    EXPECT_CALL(mock_handle(),
                ControlTransferInternal(UsbTransferDirection::INBOUND,
                                        UsbControlTransferType::VENDOR,
                                        UsbControlTransferRecipient::DEVICE, 5,
                                        6, 7, _, 0, _));

    auto params = mojom::UsbControlTransferParams::New();
    params->type = UsbControlTransferType::VENDOR;
    params->recipient = UsbControlTransferRecipient::DEVICE;
    params->request = 5;
    params->value = 6;
    params->index = 7;
    base::RunLoop loop;
    device->ControlTransferIn(
        std::move(params), static_cast<uint32_t>(fake_data.size()), 0,
        base::BindOnce(&ExpectTransferInAndThen,
                       mojom::UsbTransferStatus::COMPLETED, fake_data,
                       loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), Close());
}

TEST_F(USBDeviceImplTest, GenericTransfer) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  std::string message1 = "say hello please";
  std::vector<uint8_t> fake_outbound_data(message1.size());
  std::ranges::copy(message1, fake_outbound_data.begin());

  std::string message2 = "hello world!";
  std::vector<uint8_t> fake_inbound_data(message2.size());
  std::ranges::copy(message2, fake_inbound_data.begin());

  // Config: Interface 7, Endpoint 1 OUT (Bulk), Endpoint 1 IN (Bulk).
  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/7,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .AddEndpoint(/*interface_number=*/7,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/1,
                                 /*attributes=*/2,
                                 /*maximum_packet_size=*/64,
                                 /*polling_interval=*/0)
                    .AddEndpoint(/*interface_number=*/7,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/1 | 0x80,
                                 /*attributes=*/2,
                                 /*maximum_packet_size=*/64,
                                 /*polling_interval=*/0)
                    .Build());
  ConfigureAndClaimInterface(device.get(), /*configuration_value=*/1,
                             /*interface_number=*/7);
  AddMockOutboundData(fake_outbound_data);
  AddMockInboundData(fake_inbound_data);

  EXPECT_CALL(
      mock_handle(),
      GenericTransferInternal(UsbTransferDirection::OUTBOUND, /*endpoint=*/0x01,
                              BufferSizeIs(fake_outbound_data.size()),
                              /*timeout=*/0, _));

  {
    base::RunLoop loop;
    device->GenericTransferOut(
        /*endpoint_number=*/1, fake_outbound_data, /*timeout=*/0,
        base::BindOnce(&ExpectTransferStatusAndThen,
                       mojom::UsbTransferStatus::COMPLETED,
                       loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(),
              GenericTransferInternal(UsbTransferDirection::INBOUND,
                                      /*endpoint=*/0x81,
                                      BufferSizeIs(fake_inbound_data.size()),
                                      /*timeout=*/0, _));

  {
    base::RunLoop loop;
    device->GenericTransferIn(
        /*endpoint_number=*/1, /*length=*/fake_inbound_data.size(),
        /*timeout=*/0,
        base::BindOnce(&ExpectTransferInAndThen,
                       mojom::UsbTransferStatus::COMPLETED, fake_inbound_data,
                       loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), Close());
}

TEST_F(USBDeviceImplTest, IsochronousTransfer) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  std::vector<UsbIsochronousPacketPtr> fake_packets_in(4);
  for (auto& packet : fake_packets_in) {
    packet = mojom::UsbIsochronousPacket::New();
    packet->length = 8;
    packet->transferred_length = 8;
    packet->status = UsbTransferStatus::COMPLETED;
  }
  std::vector<UsbIsochronousPacketPtr> fake_packets_out;
  for (const auto& packet : fake_packets_in) {
    fake_packets_out.push_back(packet->Clone());
  }
  std::vector<uint32_t> fake_packet_lengths(4, 8);

  std::vector<uint32_t> expected_transferred_lengths(4, 8);

  std::string outbound_data = "aaaaaaaabbbbbbbbccccccccdddddddd";
  std::vector<uint8_t> fake_outbound_data(outbound_data.size());
  std::ranges::copy(outbound_data, fake_outbound_data.begin());

  std::string inbound_data = "ddddddddccccccccbbbbbbbbaaaaaaaa";
  std::vector<uint8_t> fake_inbound_data(inbound_data.size());
  std::ranges::copy(inbound_data, fake_inbound_data.begin());

  // Config: Interface 7, Endpoint 1 OUT (Iso), Endpoint 1 IN (Iso).
  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/7,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .AddEndpoint(/*interface_number=*/7,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/1,
                                 /*attributes=*/1,
                                 /*maximum_packet_size=*/1024,
                                 /*polling_interval=*/0)
                    .AddEndpoint(/*interface_number=*/7,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/1 | 0x80,
                                 /*attributes=*/1,
                                 /*maximum_packet_size=*/1024,
                                 /*polling_interval=*/0)
                    .Build());
  ConfigureAndClaimInterface(device.get(), /*configuration_value=*/1,
                             /*interface_number=*/7);
  AddMockOutboundPackets(fake_outbound_data, std::move(fake_packets_in));
  AddMockInboundPackets(fake_inbound_data, std::move(fake_packets_out));

  EXPECT_CALL(mock_handle(), IsochronousTransferOutInternal(
                                 /*endpoint=*/0x01, _, fake_packet_lengths,
                                 /*timeout=*/0, _));

  {
    base::RunLoop loop;
    device->IsochronousTransferOut(
        /*endpoint_number=*/1, fake_outbound_data, fake_packet_lengths,
        /*timeout=*/0,
        base::BindOnce(&ExpectPacketsOutAndThen, expected_transferred_lengths,
                       loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(),
              IsochronousTransferInInternal(
                  /*endpoint=*/0x81, fake_packet_lengths, /*timeout=*/0, _));

  {
    base::RunLoop loop;
    device->IsochronousTransferIn(
        /*endpoint_number=*/1, fake_packet_lengths, /*timeout=*/0,
        base::BindOnce(&ExpectPacketsInAndThen, fake_inbound_data,
                       expected_transferred_lengths, loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), Close());
}

TEST_F(USBDeviceImplTest, IsochronousTransferOutBufferSizeMismatch) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal);

  base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> open_future;
  device->Open(open_future.GetCallback());
  EXPECT_TRUE(open_future.Get()->is_success());

  constexpr size_t kPacketCount = 4;
  constexpr size_t kPacketLength = 8;
  std::vector<UsbIsochronousPacketPtr> fake_packets;
  for (size_t i = 0; i < kPacketCount; ++i) {
    fake_packets.push_back(mojom::UsbIsochronousPacket::New(
        /*length=*/kPacketLength, /*transferred_length=*/kPacketLength,
        UsbTransferStatus::TRANSFER_ERROR));
  }

  std::string outbound_data = "aaaaaaaabbbbbbbbccccccccdddddddd";
  std::vector<uint8_t> fake_outbound_data(outbound_data.size());
  std::ranges::copy(outbound_data, fake_outbound_data.begin());

  std::string inbound_data = "ddddddddccccccccbbbbbbbbaaaaaaaa";
  std::vector<uint8_t> fake_inbound_data(inbound_data.size());
  std::ranges::copy(inbound_data, fake_inbound_data.begin());

  // Config: Interface 7, Endpoint 1 OUT (Iso), Endpoint 1 IN (Iso).
  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/7,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .AddEndpoint(/*interface_number=*/7,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/1,
                                 /*attributes=*/1,
                                 /*maximum_packet_size=*/1024,
                                 /*polling_interval=*/0)
                    .AddEndpoint(/*interface_number=*/7,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/1 | 0x80,
                                 /*attributes=*/1,
                                 /*maximum_packet_size=*/1024,
                                 /*polling_interval=*/0)
                    .Build());
  ConfigureAndClaimInterface(device.get(), /*configuration_value=*/1,
                             /*interface_number=*/7);
  AddMockOutboundPackets(fake_outbound_data, mojo::Clone(fake_packets));
  AddMockInboundPackets(fake_inbound_data, mojo::Clone(fake_packets));

  // The `packet_lengths` parameter for IsochronousTransferOut describes the
  // number of bytes in each packet. Set the size of the last packet one byte
  // shorter than the buffer size and check that the returned packets indicate
  // a transfer error.
  std::vector<uint32_t> short_packet_lengths(kPacketCount, kPacketLength);
  short_packet_lengths.back() = kPacketLength - 1;

  base::test::TestFuture<std::vector<UsbIsochronousPacketPtr>>
      transfer_out_future;
  device->IsochronousTransferOut(
      /*endpoint_number=*/1, fake_outbound_data, short_packet_lengths,
      /*timeout=*/0, transfer_out_future.GetCallback());
  ASSERT_EQ(kPacketCount, transfer_out_future.Get().size());
  for (const auto& packet : transfer_out_future.Get()) {
    EXPECT_EQ(packet->status, UsbTransferStatus::TRANSFER_ERROR);
  }

  EXPECT_CALL(mock_handle(), Close);
}

TEST_F(USBDeviceImplTest, IsochronousTransferPacketLengthsOverflow) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal);

  base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> open_future;
  device->Open(open_future.GetCallback());
  EXPECT_TRUE(open_future.Get()->is_success());

  constexpr size_t kPacketCount = 2;
  constexpr size_t kPacketLength = 8;
  std::vector<UsbIsochronousPacketPtr> fake_packets;
  for (size_t i = 0; i < kPacketCount; ++i) {
    fake_packets.push_back(mojom::UsbIsochronousPacket::New(
        /*length=*/kPacketLength, /*transferred_length=*/kPacketLength,
        UsbTransferStatus::TRANSFER_ERROR));
  }

  std::string outbound_data = "aaaaaaaabbbbbbbb";
  std::vector<uint8_t> fake_outbound_data(outbound_data.size());
  std::ranges::copy(outbound_data, fake_outbound_data.begin());

  std::string inbound_data = "bbbbbbbbaaaaaaaa";
  std::vector<uint8_t> fake_inbound_data(inbound_data.size());
  std::ranges::copy(inbound_data, fake_inbound_data.begin());

  // Config: Interface 7, Endpoint 1 OUT (Iso), Endpoint 1 IN (Iso).
  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/7,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .AddEndpoint(/*interface_number=*/7,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/1,
                                 /*attributes=*/1,
                                 /*maximum_packet_size=*/1024,
                                 /*polling_interval=*/0)
                    .AddEndpoint(/*interface_number=*/7,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/1 | 0x80,
                                 /*attributes=*/1,
                                 /*maximum_packet_size=*/1024,
                                 /*polling_interval=*/0)
                    .Build());
  ConfigureAndClaimInterface(device.get(), /*configuration_value=*/1,
                             /*interface_number=*/7);
  AddMockOutboundPackets(fake_outbound_data, mojo::Clone(fake_packets));
  AddMockInboundPackets(fake_inbound_data, mojo::Clone(fake_packets));

  // The `packet_lengths` parameter for IsochronousTransferOut and
  // IsochronousTransferIn describes the number of bytes in each packet. Set
  // the packet sizes so the total will exceed the maximum value for uint32_t
  // and check that the returned packets indicate a transfer error.
  std::vector<uint32_t> overflow_packet_lengths = {0xffffffff, 1};

  base::test::TestFuture<std::vector<UsbIsochronousPacketPtr>>
      transfer_out_future;
  device->IsochronousTransferOut(
      /*endpoint_number=*/1, fake_outbound_data, overflow_packet_lengths,
      /*timeout=*/0, transfer_out_future.GetCallback());
  ASSERT_EQ(kPacketCount, transfer_out_future.Get().size());
  for (const auto& packet : transfer_out_future.Get()) {
    EXPECT_EQ(packet->status, UsbTransferStatus::TRANSFER_ERROR);
  }

  base::test::TestFuture<base::span<const uint8_t>,
                         std::vector<UsbIsochronousPacketPtr>>
      transfer_in_future;
  device->IsochronousTransferIn(
      /*endpoint_number=*/1, overflow_packet_lengths, /*timeout=*/0,
      transfer_in_future.GetCallback());
  ASSERT_EQ(kPacketCount, transfer_in_future.Get<1>().size());
  for (const auto& packet : transfer_in_future.Get<1>()) {
    EXPECT_EQ(packet->status, UsbTransferStatus::TRANSFER_ERROR);
  }

  EXPECT_CALL(mock_handle(), Close);
}

TEST_F(USBDeviceImplTest, ControlTransferInLengthOverLimit) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));
  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  std::vector<uint8_t> fake_data(kUsbTransferLengthLimit + 1);
  auto params = mojom::UsbControlTransferParams::New();
  params->type = UsbControlTransferType::STANDARD;
  params->recipient = UsbControlTransferRecipient::DEVICE;
  params->request = 5;
  params->value = 6;
  params->index = 7;

  EXPECT_CALL(mock_handle(), ControlTransferInternal).Times(0);
  EXPECT_CALL(mock_handle(), Close());
  {
    mojo::test::BadMessageObserver bad_message_observer;
    device->ControlTransferIn(std::move(params),
                              static_cast<uint32_t>(fake_data.size()), 0,
                              base::DoNothing());
    EXPECT_EQ(base::StringPrintf("Transfer size %zu is over the limit.",
                                 kUsbTransferLengthLimit + 1),
              bad_message_observer.WaitForBadMessage());
  }
}

TEST_F(USBDeviceImplTest, ControlTransferOutLengthOverLimit) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));
  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  std::vector<uint8_t> fake_data(kUsbTransferLengthLimit + 1);
  auto params = mojom::UsbControlTransferParams::New();
  params->type = UsbControlTransferType::STANDARD;
  params->recipient = UsbControlTransferRecipient::DEVICE;
  params->request = 5;
  params->value = 6;
  params->index = 7;

  EXPECT_CALL(mock_handle(), ControlTransferInternal).Times(0);
  EXPECT_CALL(mock_handle(), Close());
  {
    mojo::test::BadMessageObserver bad_message_observer;
    device->ControlTransferOut(std::move(params), fake_data, 0,
                               base::DoNothing());
    EXPECT_EQ(base::StringPrintf("Transfer size %zu is over the limit.",
                                 kUsbTransferLengthLimit + 1),
              bad_message_observer.WaitForBadMessage());
  }
}

TEST_F(USBDeviceImplTest, GenericTransferInLengthOverLimit) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));
  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  // Config: Interface 7, Endpoint 1 IN (Bulk).
  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/7,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .AddEndpoint(/*interface_number=*/7,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/1 | 0x80,
                                 /*attributes=*/2,
                                 /*maximum_packet_size=*/64,
                                 /*polling_interval=*/0)
                    .Build());
  ConfigureAndClaimInterface(device.get(), /*configuration_value=*/1,
                             /*interface_number=*/7);

  std::vector<uint8_t> fake_data(kUsbTransferLengthLimit + 1);
  EXPECT_CALL(mock_handle(), GenericTransferInternal).Times(0);
  EXPECT_CALL(mock_handle(), Close());
  {
    mojo::test::BadMessageObserver bad_message_observer;
    device->GenericTransferIn(/*endpoint_number=*/1,
                              /*length=*/fake_data.size(), /*timeout=*/0,
                              base::DoNothing());
    EXPECT_EQ(base::StringPrintf("Transfer size %zu is over the limit.",
                                 kUsbTransferLengthLimit + 1),
              bad_message_observer.WaitForBadMessage());
  }
}

TEST_F(USBDeviceImplTest, GenericTransferOutLengthOverLimit) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));
  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  // Config: Interface 7, Endpoint 1 OUT (Bulk).
  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/7,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .AddEndpoint(/*interface_number=*/7,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/1,
                                 /*attributes=*/2,
                                 /*maximum_packet_size=*/64,
                                 /*polling_interval=*/0)
                    .Build());
  ConfigureAndClaimInterface(device.get(), /*configuration_value=*/1,
                             /*interface_number=*/7);

  std::vector<uint8_t> fake_data(kUsbTransferLengthLimit + 1);
  EXPECT_CALL(mock_handle(), GenericTransferInternal).Times(0);
  EXPECT_CALL(mock_handle(), Close());
  {
    mojo::test::BadMessageObserver bad_message_observer;
    device->GenericTransferOut(/*endpoint_number=*/1, fake_data, /*timeout=*/0,
                               base::DoNothing());
    EXPECT_EQ(base::StringPrintf("Transfer size %zu is over the limit.",
                                 kUsbTransferLengthLimit + 1),
              bad_message_observer.WaitForBadMessage());
  }
}

TEST_F(USBDeviceImplTest, IsochronousTransferInLengthOverLimit) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));
  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  // Config: Interface 7, Endpoint 1 IN (Iso).
  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/7,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .AddEndpoint(/*interface_number=*/7,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/1 | 0x80,
                                 /*attributes=*/1,
                                 /*maximum_packet_size=*/1024,
                                 /*polling_interval=*/0)
                    .Build());
  ConfigureAndClaimInterface(device.get(), /*configuration_value=*/1,
                             /*interface_number=*/7);

  std::vector<uint32_t> fake_packet_lengths(2, kUsbTransferLengthLimit);
  EXPECT_CALL(mock_handle(), IsochronousTransferInInternal).Times(0);
  EXPECT_CALL(mock_handle(), Close());
  {
    mojo::test::BadMessageObserver bad_message_observer;
    device->IsochronousTransferIn(/*endpoint_number=*/1, fake_packet_lengths,
                                  /*timeout=*/0, base::DoNothing());
    EXPECT_EQ(base::StringPrintf("Transfer size %zu is over the limit.",
                                 kUsbTransferLengthLimit * 2),
              bad_message_observer.WaitForBadMessage());
  }
}

TEST_F(USBDeviceImplTest, IsochronousTransferOutLengthOverLimit) {
  mojo::Remote<mojom::UsbDevice> device = GetMockDeviceProxy();

  EXPECT_CALL(mock_device(), OpenInternal(_));
  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  // Config: Interface 7, Endpoint 1 OUT (Iso).
  AddMockConfig(ConfigBuilder(/*configuration_value=*/1)
                    .AddInterface(/*interface_number=*/7,
                                  /*alternate_setting=*/0,
                                  /*class_code=*/1,
                                  /*subclass_code=*/2,
                                  /*protocol_code=*/3)
                    .AddEndpoint(/*interface_number=*/7,
                                 /*alternate_setting=*/0,
                                 /*endpoint_address=*/1,
                                 /*attributes=*/1,
                                 /*maximum_packet_size=*/1024,
                                 /*polling_interval=*/0)
                    .Build());
  ConfigureAndClaimInterface(device.get(), /*configuration_value=*/1,
                             /*interface_number=*/7);

  std::vector<uint32_t> fake_packet_lengths(2, kUsbTransferLengthLimit);
  std::vector<uint8_t> fake_data(kUsbTransferLengthLimit * 2);
  EXPECT_CALL(mock_handle(), IsochronousTransferOutInternal).Times(0);
  EXPECT_CALL(mock_handle(), Close());
  {
    mojo::test::BadMessageObserver bad_message_observer;
    device->IsochronousTransferOut(/*endpoint_number=*/1, fake_data,
                                   fake_packet_lengths, /*timeout=*/0,
                                   base::DoNothing());
    EXPECT_EQ(base::StringPrintf("Transfer size %zu is over the limit.",
                                 kUsbTransferLengthLimit * 2),
              bad_message_observer.WaitForBadMessage());
  }
}

class USBDeviceImplSecurityKeyTest : public USBDeviceImplTest,
                                     public testing::WithParamInterface<bool> {
};

TEST_P(USBDeviceImplSecurityKeyTest, SecurityKeyControlTransferBlocked) {
  const bool allow_security_key_requests = GetParam();
  mojo::Remote<mojom::UsbDevice> device;
  if (allow_security_key_requests) {
    device = GetMockSecurityKeyDeviceProxy();
  } else {
    device = GetMockDeviceProxy();
  }

  EXPECT_CALL(mock_device(), OpenInternal(_));

  {
    base::test::TestFuture<mojom::UsbOpenDeviceResultPtr> future;
    device->Open(future.GetCallback());
    EXPECT_TRUE(future.Get()->is_success());
  }

  AddMockConfig(ConfigBuilder(1).AddInterface(7, 0, 1, 2, 3).Build());
  EXPECT_CALL(mock_handle(), SetConfigurationInternal(1, _));

  {
    base::RunLoop loop;
    device->SetConfiguration(
        1, base::BindOnce(&ExpectResultAndThen, true, loop.QuitClosure()));
    loop.Run();
  }

  auto data_span = base::byte_span_from_cstring(
      mojom::UsbControlTransferParams::kSecurityKeyAOAModel);
  const std::vector<uint8_t> data(data_span.begin(), data_span.end());

  if (allow_security_key_requests) {
    AddMockOutboundData(data);
    EXPECT_CALL(mock_handle(),
                ControlTransferInternal(UsbTransferDirection::OUTBOUND,
                                        UsbControlTransferType::VENDOR,
                                        UsbControlTransferRecipient::DEVICE, 52,
                                        0, 1, _, 0, _));
  }

  {
    // This control transfer should be rejected, unless
    // |allow_security_key_requests| is true, because it's a request to
    // trigger security key functionality on Android devices.

    auto params = mojom::UsbControlTransferParams::New();
    params->type = UsbControlTransferType::VENDOR;
    params->recipient = UsbControlTransferRecipient::DEVICE;
    params->request = 52;
    params->value = 0;
    params->index = 1;
    base::RunLoop loop;
    device->ControlTransferOut(
        std::move(params), data, 0,
        base::BindOnce(&ExpectTransferStatusAndThen,
                       allow_security_key_requests
                           ? mojom::UsbTransferStatus::COMPLETED
                           : mojom::UsbTransferStatus::PERMISSION_DENIED,
                       loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_CALL(mock_handle(), Close());
}

INSTANTIATE_TEST_SUITE_P(USBDeviceImplSecurityKeyTests,
                         USBDeviceImplSecurityKeyTest,
                         testing::Values(false, true));

}  // namespace usb
}  // namespace device
