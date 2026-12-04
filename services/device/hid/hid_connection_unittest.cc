// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/device/hid/hid_connection.h"

#include <stddef.h>

#include <memory>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/ref_counted_memory.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/test_io_thread.h"
#include "build/build_config.h"
#include "services/device/hid/hid_collection.h"
#include "services/device/hid/hid_connection.h"
#include "services/device/hid/hid_service.h"
#include "services/device/public/cpp/device_features.h"
#include "services/device/public/cpp/hid/hid_blocklist.h"
#include "services/device/public/cpp/test/test_report_descriptors.h"
#include "services/device/public/mojom/hid.mojom.h"
#include "services/device/test/usb_test_gadget.h"
#include "services/device/usb/usb_device.h"
#include "services/device/usb/usb_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace device {

namespace {

using ::base::test::TestFuture;

// Helper class that can be used to block until a HID device with a particular
// serial number is available. Example usage:
//
//   DeviceCatcher device_catcher("ABC123");
//   std::string device_guid = device_catcher.WaitForDevice();
//   /* Call HidService::Connect(device_guid) to open the device. */
//
class DeviceCatcher : HidService::Observer {
 public:
  DeviceCatcher(HidService* hid_service, const std::u16string& serial_number)
      : serial_number_(base::UTF16ToUTF8(serial_number)) {
    hid_service->GetDevices(
        base::BindOnce(&DeviceCatcher::OnEnumerationComplete,
                       base::Unretained(this), hid_service));
  }
  DeviceCatcher(DeviceCatcher&) = delete;
  DeviceCatcher& operator=(DeviceCatcher&) = delete;

  const std::string& WaitForDevice() {
    run_loop_.Run();
    observation_.Reset();
    return device_guid_;
  }

 private:
  void OnEnumerationComplete(HidService* hid_service,
                             std::vector<mojom::HidDeviceInfoPtr> devices) {
    for (auto& device_info : devices) {
      if (device_info->serial_number == serial_number_) {
        device_guid_ = device_info->guid;
        run_loop_.Quit();
        break;
      }
    }
    observation_.Observe(hid_service);
  }

  void OnDeviceAdded(mojom::HidDeviceInfoPtr device_info) override {
    if (device_info->serial_number == serial_number_) {
      device_guid_ = device_info->guid;
      run_loop_.Quit();
    }
  }

  std::string serial_number_;
  base::ScopedObservation<HidService, HidService::Observer> observation_{this};
  base::RunLoop run_loop_;
  std::string device_guid_;
};

class TestConnectCallback {
 public:
  TestConnectCallback() = default;
  TestConnectCallback(TestConnectCallback&) = delete;
  TestConnectCallback& operator=(TestConnectCallback&) = delete;
  ~TestConnectCallback() = default;

  void SetConnection(scoped_refptr<HidConnection> connection) {
    connection_ = connection;
    run_loop_.Quit();
  }

  scoped_refptr<HidConnection> WaitForConnection() {
    run_loop_.Run();
    return connection_;
  }

  HidService::ConnectCallback GetCallback() {
    return base::BindOnce(&TestConnectCallback::SetConnection,
                          base::Unretained(this));
  }

 private:
  base::RunLoop run_loop_;
  scoped_refptr<HidConnection> connection_;
};

class TestIoCallback {
 public:
  TestIoCallback() = default;
  TestIoCallback(TestIoCallback&) = delete;
  TestIoCallback& operator=(TestIoCallback&) = delete;
  ~TestIoCallback() = default;

  void SetReadResult(bool success,
                     scoped_refptr<base::RefCountedBytes> buffer,
                     size_t size) {
    result_ = success;
    buffer_ = buffer;
    size_ = size;
    run_loop_.Quit();
  }

  void SetWriteResult(bool success) {
    result_ = success;
    run_loop_.Quit();
  }

  bool WaitForResult() {
    run_loop_.Run();
    return result_;
  }

  HidConnection::ReadCallback GetReadCallback() {
    return base::BindOnce(&TestIoCallback::SetReadResult,
                          base::Unretained(this));
  }
  HidConnection::WriteCallback GetWriteCallback() {
    return base::BindOnce(&TestIoCallback::SetWriteResult,
                          base::Unretained(this));
  }
  scoped_refptr<base::RefCountedBytes> buffer() const { return buffer_; }
  size_t size() const { return size_; }

 private:
  base::RunLoop run_loop_;
  bool result_;
  size_t size_;
  scoped_refptr<base::RefCountedBytes> buffer_;
};

}  // namespace

class HidConnectionTest : public testing::Test {
 public:
  HidConnectionTest()
      : task_environment_(base::test::TaskEnvironment::MainThreadType::UI),
        io_thread_(base::TestIOThread::kAutoStart) {}
  HidConnectionTest(HidConnectionTest&) = delete;
  HidConnectionTest& operator=(HidConnectionTest&) = delete;

 protected:
  void SetUp() override {
    if (!UsbTestGadget::IsTestEnabled() || !usb_service_) {
      return;
    }

    service_ = HidService::Create();
    ASSERT_TRUE(service_);

    usb_service_ = UsbService::Create();
    test_gadget_ =
        UsbTestGadget::Claim(usb_service_.get(), io_thread_.task_runner());
    ASSERT_TRUE(test_gadget_);
    ASSERT_TRUE(test_gadget_->SetType(UsbTestGadget::HID_ECHO));

    DeviceCatcher device_catcher(service_.get(),
                                 test_gadget_->GetDevice()->serial_number());
    device_guid_ = device_catcher.WaitForDevice();
    ASSERT_FALSE(device_guid_.empty());
  }

  base::test::TaskEnvironment task_environment_;
  base::TestIOThread io_thread_;
  std::unique_ptr<HidService> service_;
  std::unique_ptr<UsbTestGadget> test_gadget_;
  std::unique_ptr<UsbService> usb_service_;
  std::string device_guid_;
};

TEST_F(HidConnectionTest, ReadWrite) {
  if (!UsbTestGadget::IsTestEnabled()) {
    return;
  }

  TestConnectCallback connect_callback;
  service_->Connect(device_guid_, /*allow_protected_reports=*/false,
                    /*allow_fido_reports=*/false,
                    connect_callback.GetCallback());
  scoped_refptr<HidConnection> conn = connect_callback.WaitForConnection();
  ASSERT_TRUE(conn.get());

  const char kBufferSize = 9;
  for (char i = 0; i < 8; ++i) {
    auto buffer = base::MakeRefCounted<base::RefCountedBytes>(kBufferSize);
    buffer->as_vector()[0] = 0;
    for (unsigned char j = 1; j < kBufferSize; ++j) {
      buffer->as_vector()[j] = i + j - 1;
    }

    TestIoCallback write_callback;
    conn->Write(buffer, write_callback.GetWriteCallback());
    ASSERT_TRUE(write_callback.WaitForResult());

    TestIoCallback read_callback;
    conn->Read(read_callback.GetReadCallback());
    ASSERT_TRUE(read_callback.WaitForResult());
    ASSERT_EQ(9UL, read_callback.size());
    ASSERT_EQ(0, read_callback.buffer()->as_vector()[0]);
    for (unsigned char j = 1; j < kBufferSize; ++j) {
      ASSERT_EQ(i + j - 1, read_callback.buffer()->as_vector()[j]);
    }
  }

  conn->Close();
}

namespace {

// A test implementation of HidConnection where the platform operations always
// succeed.
class TestHidConnection : public HidConnection {
 public:
  TestHidConnection(scoped_refptr<HidDeviceInfo> device_info,
                    bool allow_protected_reports,
                    bool allow_fido_reports)
      : HidConnection(device_info,
                      allow_protected_reports,
                      allow_fido_reports) {}
  TestHidConnection(const TestHidConnection&) = delete;
  TestHidConnection& operator=(TestHidConnection&) = delete;

  void PlatformClose() override {}
  void PlatformWrite(scoped_refptr<base::RefCountedBytes> buffer,
                     WriteCallback callback) override {
    std::move(callback).Run(/*success=*/true);
  }
  void PlatformGetFeatureReport(uint8_t report_id,
                                ReadCallback callback) override {
    auto buffer =
        base::MakeRefCounted<base::RefCountedBytes>(std::vector<uint8_t>{42});
    std::move(callback).Run(/*success=*/true, buffer, buffer->size());
  }
  void PlatformSendFeatureReport(scoped_refptr<base::RefCountedBytes> buffer,
                                 WriteCallback callback) override {
    std::move(callback).Run(/*success=*/true);
  }
  void SimulateInputReport(scoped_refptr<base::RefCountedBytes> buffer) {
    ProcessInputReport(buffer, buffer->size());
  }

 private:
  ~TestHidConnection() override = default;
};

}  // namespace

class HidConnectionProtectedReportTest : public testing::Test,
                                         HidConnection::Client {
 public:
  HidConnectionProtectedReportTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kWebHidRecursiveFiltering);
  }
  HidConnectionProtectedReportTest(const HidConnectionProtectedReportTest&) =
      delete;
  HidConnectionProtectedReportTest& operator=(
      const HidConnectionProtectedReportTest&) = delete;
  ~HidConnectionProtectedReportTest() override = default;

  scoped_refptr<HidDeviceInfo> CreateHidDeviceInfo(
      base::span<const uint8_t> report_descriptor,
      uint16_t vendor_id = 0x1234,
      uint16_t product_id = 0xabcd) {
#if BUILDFLAG(IS_MAC)
    const uint64_t kTestDeviceId = 0;
#elif BUILDFLAG(IS_WIN)
    const wchar_t* const kTestDeviceId = L"0";
#else
    const char* const kTestDeviceId = "0";
#endif
    return base::MakeRefCounted<HidDeviceInfo>(
        kTestDeviceId, "physical-device-id", vendor_id, product_id,
        "product-name", "serial-number", mojom::HidBusType::kHIDBusTypeUSB,
        report_descriptor);
  }

  scoped_refptr<HidDeviceInfo> CreateHidDeviceInfo(
      mojom::HidCollectionInfoPtr collection,
      size_t max_input_report_size,
      size_t max_output_report_size,
      size_t max_feature_report_size,
      uint16_t vendor_id = 0x1234,
      uint16_t product_id = 0xabcd) {
#if BUILDFLAG(IS_MAC)
    const uint64_t kTestDeviceId = 0;
#elif BUILDFLAG(IS_WIN)
    const wchar_t* const kTestDeviceId = L"0";
#else
    const char* const kTestDeviceId = "0";
#endif
    return base::MakeRefCounted<HidDeviceInfo>(
        kTestDeviceId, "physical-device-id", "interface-id", vendor_id,
        product_id, "product-name", "serial-number",
        mojom::HidBusType::kHIDBusTypeUSB, std::move(collection),
        max_input_report_size, max_output_report_size, max_feature_report_size);
  }

  void CreateConnection(scoped_refptr<HidDeviceInfo> device_info,
                        bool allow_protected_reports = false,
                        bool allow_fido_reports = false) {
    connection_ = base::MakeRefCounted<TestHidConnection>(
        device_info, allow_protected_reports, allow_fido_reports);
  }

  void SetConnectionClient() { connection_->SetClient(this); }

  TestHidConnection& connection() { return *connection_.get(); }

  bool HasNextInputReport() { return input_report_future_.IsReady(); }

  std::pair<scoped_refptr<base::RefCountedBytes>, size_t>
  TakeNextInputReport() {
    return input_report_future_.Take();
  }

 private:
  // HidConnection::Client:
  void OnInputReport(scoped_refptr<base::RefCountedBytes> buffer,
                     size_t size) override {
    input_report_future_.SetValue(buffer, size);
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  scoped_refptr<TestHidConnection> connection_;
  base::test::TestFuture<scoped_refptr<base::RefCountedBytes>, size_t>
      input_report_future_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(HidConnectionProtectedReportTest, UnprotectedReadWrite) {
  // Simulate a connection to a device with input, output, and feature reports.
  // No reports are protected.
  auto device_info =
      CreateHidDeviceInfo(TestReportDescriptors::SonyDualshock3Usb());
  ASSERT_TRUE(device_info);
  CreateConnection(device_info);

  // Simulate an input report and read it.
  TestFuture<bool, scoped_refptr<base::RefCountedBytes>, size_t> read_future;
  auto buffer =
      base::MakeRefCounted<base::RefCountedBytes>(std::vector<uint8_t>{1});
  connection().SimulateInputReport(buffer);
  connection().Read(read_future.GetCallback());
  EXPECT_TRUE(read_future.Get<0>());

  SetConnectionClient();

  // Simulate another input report. This time it should notify the connection
  // client.
  connection().SimulateInputReport(buffer);
  TakeNextInputReport();

  // Write an output report.
  TestFuture<bool> write_future;
  connection().Write(buffer, write_future.GetCallback());
  EXPECT_TRUE(write_future.Get());

  // Get a feature report.
  TestFuture<bool, scoped_refptr<base::RefCountedBytes>, size_t>
      get_feature_future;
  connection().GetFeatureReport(/*report_id=*/1,
                                get_feature_future.GetCallback());
  EXPECT_TRUE(get_feature_future.Get<0>());

  // Send a feature report.
  TestFuture<bool> send_feature_future;
  connection().SendFeatureReport(buffer, send_feature_future.GetCallback());
  EXPECT_TRUE(send_feature_future.Get());

  // Close the connection.
  connection().Close();
  EXPECT_TRUE(connection().closed());
}

TEST_F(HidConnectionProtectedReportTest, ProtectedReportsWithClient) {
  // Simulate a connection to a device with protected input and output reports
  // and an unprotected feature report. Input and output reports are protected
  // because the device has the Generic Desktop Keyboard usage.
  auto device_info =
      CreateHidDeviceInfo(TestReportDescriptors::RfideasPcproxBadgeReader());
  ASSERT_TRUE(device_info);
  CreateConnection(device_info);

  SetConnectionClient();

  // Simulate an input report after setting the connection client. The
  // report should not be received by the client.
  auto buffer =
      base::MakeRefCounted<base::RefCountedBytes>(std::vector<uint8_t>{0});
  connection().SimulateInputReport(buffer);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(HasNextInputReport());

  // Try to write a protected output report. It should be blocked.
  TestFuture<bool> write_future;
  connection().Write(buffer, write_future.GetCallback());
  EXPECT_FALSE(write_future.Get());

  // Get a feature report. It should succeed.
  TestFuture<bool, scoped_refptr<base::RefCountedBytes>, size_t>
      get_feature_future;
  connection().GetFeatureReport(/*report_id=*/0,
                                get_feature_future.GetCallback());
  EXPECT_TRUE(get_feature_future.Get<0>());

  // Send a feature report. It should succeed.
  TestFuture<bool> send_feature_future;
  connection().SendFeatureReport(buffer, send_feature_future.GetCallback());
  EXPECT_TRUE(send_feature_future.Get());

  // Close the connection.
  connection().Close();
  EXPECT_TRUE(connection().closed());
}

TEST_F(HidConnectionProtectedReportTest, ProtectedInputReportWithoutClient) {
  // Simulate a connection to a device with protected input reports.
  auto device_info = CreateHidDeviceInfo(TestReportDescriptors::Mouse());
  ASSERT_TRUE(device_info);
  CreateConnection(device_info);

  // Simulate an input report. It should be ignored.
  TestFuture<bool, scoped_refptr<base::RefCountedBytes>, size_t> read_future;
  auto buffer =
      base::MakeRefCounted<base::RefCountedBytes>(std::vector<uint8_t>{0});
  connection().SimulateInputReport(buffer);
  connection().Read(read_future.GetCallback());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(read_future.IsReady());

  // Close the connection.
  connection().Close();
  EXPECT_TRUE(connection().closed());
}

TEST_F(HidConnectionProtectedReportTest, AllowProtectedReportsAllowsFido) {
  // Simulate a blocklisted FIDO device.
  auto device_info = CreateHidDeviceInfo(TestReportDescriptors::FidoU2fHid());
  ASSERT_TRUE(device_info);
  ASSERT_EQ(device_info->collections().size(), 1u);
  ASSERT_EQ(device_info->collections()[0]->usage->usage_page, mojom::kPageFido);

  // Simulate a connection from a client allowed to access protected reports.
  CreateConnection(device_info, /*allow_protected_reports=*/true);

  // Simulate an input report.
  TestFuture<bool, scoped_refptr<base::RefCountedBytes>, size_t> read_future;
  auto buffer =
      base::MakeRefCounted<base::RefCountedBytes>(std::vector<uint8_t>{0});
  connection().SimulateInputReport(buffer);
  connection().Read(read_future.GetCallback());
  EXPECT_TRUE(read_future.Get<0>());

  // Simulate an output report.
  TestFuture<bool> write_future;
  connection().Write(buffer, write_future.GetCallback());
  EXPECT_TRUE(write_future.Get());

  // Close the connection.
  connection().Close();
  EXPECT_TRUE(connection().closed());
}

TEST_F(HidConnectionProtectedReportTest, AllowFidoReportsAllowsFido) {
  // Simulate a FIDO security key.
  auto device_info = CreateHidDeviceInfo(TestReportDescriptors::FidoU2fHid());
  ASSERT_TRUE(device_info);
  ASSERT_EQ(device_info->collections().size(), 1u);
  ASSERT_EQ(device_info->collections()[0]->usage->usage_page, mojom::kPageFido);

  // Simulate a connection from a FIDO-privileged origin.
  CreateConnection(device_info, /*allow_protected_reports=*/false,
                   /*allow_fido_reports=*/true);

  // Simulate an input report.
  TestFuture<bool, scoped_refptr<base::RefCountedBytes>, size_t> read_future;
  auto buffer =
      base::MakeRefCounted<base::RefCountedBytes>(std::vector<uint8_t>{0});
  connection().SimulateInputReport(buffer);
  connection().Read(read_future.GetCallback());
  EXPECT_TRUE(read_future.Get<0>());

  // Simulate an output report.
  TestFuture<bool> write_future;
  connection().Write(buffer, write_future.GetCallback());
  EXPECT_TRUE(write_future.Get());

  // Close the connection.
  connection().Close();
  EXPECT_TRUE(connection().closed());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(HidConnectionProtectedReportTest,
       AllowFidoReportsAllowsNonFidoSecurityKey) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kSecurityKeyHidInterfacesAreFido);

  // Simulate a known security key without FIDO capabilities.
  auto known_security_keys =
      device::HidBlocklist::GetKnownSecurityKeysForTesting();
  ASSERT_GE(known_security_keys.size(), 1u);
  const auto& [vendor_id, product_id] = known_security_keys.front();
  auto device_info = CreateHidDeviceInfo(
      TestReportDescriptors::VendorDefinedInputOutput(), vendor_id, product_id);
  ASSERT_TRUE(device_info);
  ASSERT_TRUE(HidBlocklist::IsKnownSecurityKey(device_info->vendor_id(),
                                               device_info->product_id()));

  // Simulate a connection from a FIDO-privileged origin.
  CreateConnection(device_info, /*allow_protected_reports=*/false,
                   /*allow_fido_reports=*/true);

  // Simulate an input report.
  TestFuture<bool, scoped_refptr<base::RefCountedBytes>, size_t> read_future;
  auto buffer =
      base::MakeRefCounted<base::RefCountedBytes>(std::vector<uint8_t>{0});
  connection().SimulateInputReport(buffer);
  connection().Read(read_future.GetCallback());
  EXPECT_TRUE(read_future.Get<0>());

  // Simulate an output report.
  TestFuture<bool> write_future;
  connection().Write(buffer, write_future.GetCallback());
  EXPECT_TRUE(write_future.Get());

  // Close the connection.
  connection().Close();
  EXPECT_TRUE(connection().closed());
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(HidConnectionProtectedReportTest, InvisibleConstFeatureReport) {
  auto collection = HidCollection(nullptr, mojom::kPageGenericDesktop,
                                  mojom::kGenericDesktopMouse,
                                  mojom::kHIDCollectionTypeApplication);
  auto device_info_size = CreateHidDeviceInfo(collection.ToMojo(), 0, 0,
                                              /*max_feature_report_size=*/1);
  CreateConnection(device_info_size);

  // Read protected invisible input report.
  TestFuture<bool, scoped_refptr<base::RefCountedBytes>, size_t> read_future;
  auto buffer =
      base::MakeRefCounted<base::RefCountedBytes>(std::vector<uint8_t>{0});
  connection().SimulateInputReport(buffer);
  connection().Read(read_future.GetCallback());
  EXPECT_FALSE(read_future.Get<0>());

  SetConnectionClient();

  // Write protected invisible output report.
  TestFuture<bool> write_future;
  connection().Write(buffer, write_future.GetCallback());
  EXPECT_FALSE(write_future.Get());

  // Read unprotected invisible feature report.
  TestFuture<bool, scoped_refptr<base::RefCountedBytes>, size_t>
      get_feature_future;
  connection().GetFeatureReport(/*report_id=*/0,
                                get_feature_future.GetCallback());
  EXPECT_TRUE(get_feature_future.Get<0>());

  // Write unprotected invisible feature report.
  TestFuture<bool> send_feature_future;
  connection().SendFeatureReport(buffer, send_feature_future.GetCallback());
  EXPECT_TRUE(send_feature_future.Get());

  // Close the connection.
  connection().Close();
  EXPECT_TRUE(connection().closed());
}

TEST_F(HidConnectionProtectedReportTest, FidoReportsInNestedCollectionBlocked) {
  // Simulate a device with a vendor-defined top-level collection containing a
  // nested FIDO application collection that defines input and output reports.
  auto device_info =
      CreateHidDeviceInfo(TestReportDescriptors::VendorWithNestedFido());
  ASSERT_TRUE(device_info);
  ASSERT_EQ(device_info->collections().size(), 1u);
  EXPECT_EQ(device_info->collections()[0]->usage->usage_page,
            mojom::kPageVendor);
  CreateConnection(device_info);

  SetConnectionClient();

  // Simulate an input report from the nested FIDO collection. It should not be
  // received by the client.
  auto buffer =
      base::MakeRefCounted<base::RefCountedBytes>(std::vector<uint8_t>{1});
  connection().SimulateInputReport(buffer);
  EXPECT_FALSE(HasNextInputReport());

  // Try to write an output report to the nested FIDO collection. It should be
  // blocked.
  TestFuture<bool> write_future;
  connection().Write(buffer, write_future.GetCallback());
  EXPECT_FALSE(write_future.Get());

  // Close the connection.
  connection().Close();
  EXPECT_TRUE(connection().closed());
}

TEST_F(HidConnectionProtectedReportTest,
       AllowFidoReportsAllowsFidoInNestedCollection) {
  // Simulate a device with a vendor-defined top-level collection containing a
  // nested FIDO application collection that defines input and output reports.
  auto device_info =
      CreateHidDeviceInfo(TestReportDescriptors::VendorWithNestedFido());
  ASSERT_TRUE(device_info);

  // Simulate a connection from a FIDO-privileged origin.
  CreateConnection(device_info, /*allow_protected_reports=*/false,
                   /*allow_fido_reports=*/true);

  // Simulate an input report.
  TestFuture<bool, scoped_refptr<base::RefCountedBytes>, size_t> read_future;
  auto buffer =
      base::MakeRefCounted<base::RefCountedBytes>(std::vector<uint8_t>{1});
  connection().SimulateInputReport(buffer);
  connection().Read(read_future.GetCallback());
  EXPECT_TRUE(read_future.Get<0>());

  // Simulate an output report.
  TestFuture<bool> write_future;
  connection().Write(buffer, write_future.GetCallback());
  EXPECT_TRUE(write_future.Get());

  // Close the connection.
  connection().Close();
  EXPECT_TRUE(connection().closed());
}

TEST_F(HidConnectionProtectedReportTest,
       KeyboardReportsInNestedCollectionBlocked) {
  // Simulate a device with a vendor-defined top-level collection containing a
  // nested keyboard application collection that defines an input report.
  auto device_info =
      CreateHidDeviceInfo(TestReportDescriptors::VendorWithNestedKeyboard());
  ASSERT_TRUE(device_info);
  ASSERT_EQ(device_info->collections().size(), 1u);
  EXPECT_EQ(device_info->collections()[0]->usage->usage_page,
            mojom::kPageVendor);
  CreateConnection(device_info);

  SetConnectionClient();

  // Simulate an input report from the nested keyboard collection. It should
  // not be received by the client.
  auto buffer =
      base::MakeRefCounted<base::RefCountedBytes>(std::vector<uint8_t>{1});
  connection().SimulateInputReport(buffer);
  EXPECT_FALSE(HasNextInputReport());

  // Close the connection.
  connection().Close();
  EXPECT_TRUE(connection().closed());
}

TEST_F(HidConnectionProtectedReportTest,
       SiblingCollectionsWithoutReportIdsProtected) {
  constexpr uint8_t kTestReportId = 0;

  // Simulate a device without report IDs where a vendor application collection
  // precedes an always-protected keyboard collection.
  auto vendor_collection = mojom::HidCollectionInfo::New();
  vendor_collection->usage = mojom::HidUsageAndPage::New(1, mojom::kPageVendor);
  vendor_collection->collection_type = mojom::kHIDCollectionTypeApplication;
  auto vendor_report = mojom::HidReportDescription::New();
  vendor_report->report_id = kTestReportId;
  vendor_collection->input_reports.push_back(std::move(vendor_report));

  auto keyboard_collection = mojom::HidCollectionInfo::New();
  keyboard_collection->usage = mojom::HidUsageAndPage::New(
      mojom::kGenericDesktopKeyboard, mojom::kPageGenericDesktop);
  keyboard_collection->collection_type = mojom::kHIDCollectionTypeApplication;
  auto keyboard_report = mojom::HidReportDescription::New();
  keyboard_report->report_id = kTestReportId;
  keyboard_collection->input_reports.push_back(std::move(keyboard_report));

  auto device_info = CreateHidDeviceInfo(std::move(vendor_collection),
                                         /*max_input_report_size=*/1,
                                         /*max_output_report_size=*/0,
                                         /*max_feature_report_size=*/0);
  auto keyboard_device_info =
      CreateHidDeviceInfo(std::move(keyboard_collection),
                          /*max_input_report_size=*/1,
                          /*max_output_report_size=*/0,
                          /*max_feature_report_size=*/0);
  device_info->AppendDeviceInfo(keyboard_device_info);
  ASSERT_FALSE(device_info->has_report_id());
  ASSERT_EQ(device_info->collections().size(), 2u);

  CreateConnection(device_info);
  SetConnectionClient();

  // Simulate an input report on the device without report IDs.
  // Although the vendor collection is first, the sibling keyboard collection
  // causes all report 0 input reports to be protected and blocked from
  // delivery.
  auto buffer = base::MakeRefCounted<base::RefCountedBytes>(
      std::vector<uint8_t>{kTestReportId});
  connection().SimulateInputReport(buffer);
  EXPECT_FALSE(HasNextInputReport());

  connection().Close();
  EXPECT_TRUE(connection().closed());
}

TEST_F(HidConnectionProtectedReportTest,
       SiblingCollectionsWithoutReportIdsUnprotected) {
  constexpr uint8_t kTestReportId = 0;

  // Verify that an unprotected sibling pair still allows delivery.
  auto vendor1 = mojom::HidCollectionInfo::New();
  vendor1->usage = mojom::HidUsageAndPage::New(1, mojom::kPageVendor);
  vendor1->collection_type = mojom::kHIDCollectionTypeApplication;
  auto report1 = mojom::HidReportDescription::New();
  report1->report_id = kTestReportId;
  vendor1->input_reports.push_back(std::move(report1));

  auto vendor2 = mojom::HidCollectionInfo::New();
  vendor2->usage = mojom::HidUsageAndPage::New(2, mojom::kPageVendor);
  vendor2->collection_type = mojom::kHIDCollectionTypeApplication;
  auto report2 = mojom::HidReportDescription::New();
  report2->report_id = kTestReportId;
  vendor2->input_reports.push_back(std::move(report2));

  auto dev = CreateHidDeviceInfo(std::move(vendor1),
                                 /*max_input_report_size=*/1,
                                 /*max_output_report_size=*/0,
                                 /*max_feature_report_size=*/0);
  dev->AppendDeviceInfo(CreateHidDeviceInfo(std::move(vendor2),
                                            /*max_input_report_size=*/1,
                                            /*max_output_report_size=*/0,
                                            /*max_feature_report_size=*/0));
  CreateConnection(dev);
  SetConnectionClient();

  auto buffer = base::MakeRefCounted<base::RefCountedBytes>(
      std::vector<uint8_t>{kTestReportId});
  connection().SimulateInputReport(buffer);
  EXPECT_TRUE(HasNextInputReport());
  auto [received_buffer, received_size] = TakeNextInputReport();
  EXPECT_EQ(received_buffer, buffer);
  connection().Close();
  EXPECT_TRUE(connection().closed());
}

TEST_F(HidConnectionProtectedReportTest,
       SiblingCollectionsWithSharedReportIdProtected) {
  // Simulate a device with two top-level collections sharing report ID 1:
  // TLC 1 is Vendor (Usage Page 0xFF00, Usage 0x01, Report ID 1) and TLC 2 is
  // Generic Desktop / Keyboard (Report ID 1).
  constexpr uint8_t kLeadingVendorDesc[] = {
      0x06, 0x00, 0xFF, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x01, 0x09, 0x01, 0x15,
      0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02, 0xC0, 0x05,
      0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01, 0x05, 0x07, 0x19, 0xE0, 0x29,
      0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x95,
      0x01, 0x75, 0x08, 0x81, 0x01, 0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25,
      0x65, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0,
  };
  auto leading_vendor_device = CreateHidDeviceInfo(kLeadingVendorDesc);
  ASSERT_TRUE(leading_vendor_device);
  ASSERT_TRUE(leading_vendor_device->has_report_id());
  ASSERT_EQ(leading_vendor_device->collections().size(), 2u);
  EXPECT_EQ(leading_vendor_device->collections()[0]->usage->usage_page,
            mojom::kPageVendor);
  EXPECT_EQ(leading_vendor_device->collections()[1]->usage->usage_page,
            mojom::kPageGenericDesktop);
  CreateConnection(leading_vendor_device);
  SetConnectionClient();

  auto buffer =
      base::MakeRefCounted<base::RefCountedBytes>(std::vector<uint8_t>{1});
  connection().SimulateInputReport(buffer);
  EXPECT_FALSE(HasNextInputReport());
  connection().Close();
  EXPECT_TRUE(connection().closed());

  // Verify the opposite declaration order (keyboard collection first, followed
  // by a vendor collection sharing report ID 1) is also blocked.
  constexpr uint8_t kTrailingVendorDesc[] = {
      0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01, 0x05, 0x07, 0x19, 0xE0,
      0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
      0x95, 0x01, 0x75, 0x08, 0x81, 0x01, 0x95, 0x06, 0x75, 0x08, 0x15, 0x00,
      0x25, 0x65, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0, 0x06,
      0x00, 0xFF, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x01, 0x09, 0x01, 0x15, 0x00,
      0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02, 0xC0,
  };
  auto trailing_vendor_device = CreateHidDeviceInfo(kTrailingVendorDesc);
  ASSERT_TRUE(trailing_vendor_device);
  ASSERT_TRUE(trailing_vendor_device->has_report_id());
  ASSERT_EQ(trailing_vendor_device->collections().size(), 2u);
  CreateConnection(trailing_vendor_device);
  SetConnectionClient();

  connection().SimulateInputReport(buffer);
  EXPECT_FALSE(HasNextInputReport());
  connection().Close();
  EXPECT_TRUE(connection().closed());
}

TEST_F(HidConnectionProtectedReportTest, CollectionTypeAffectsProtection) {
  constexpr uint8_t kTestReportId = 1;

  // Case 1: Collection type is Physical (0). Reports should NOT be protected.
  {
    auto collection = mojom::HidCollectionInfo::New();
    collection->usage = mojom::HidUsageAndPage::New(
        mojom::kGenericDesktopKeyboard, mojom::kPageGenericDesktop);
    collection->collection_type = mojom::kHIDCollectionTypePhysical;
    collection->report_ids.push_back(kTestReportId);
    auto report = mojom::HidReportDescription::New();
    report->report_id = kTestReportId;
    collection->input_reports.push_back(std::move(report));

    auto device_info = CreateHidDeviceInfo(std::move(collection),
                                           /*max_input_report_size=*/1,
                                           /*max_output_report_size=*/0,
                                           /*max_feature_report_size=*/0);
    CreateConnection(device_info);

    TestFuture<bool, scoped_refptr<base::RefCountedBytes>, size_t> read_future;
    auto buffer = base::MakeRefCounted<base::RefCountedBytes>(
        std::vector<uint8_t>{kTestReportId});
    connection().SimulateInputReport(buffer);
    connection().Read(read_future.GetCallback());
    EXPECT_TRUE(read_future.Get<0>());
    connection().Close();
  }

  // Case 2: Collection type is Application (1). Reports SHOULD be protected.
  {
    auto collection = mojom::HidCollectionInfo::New();
    collection->usage = mojom::HidUsageAndPage::New(
        mojom::kGenericDesktopKeyboard, mojom::kPageGenericDesktop);
    collection->collection_type = mojom::kHIDCollectionTypeApplication;
    collection->report_ids.push_back(kTestReportId);
    auto report = mojom::HidReportDescription::New();
    report->report_id = kTestReportId;
    collection->input_reports.push_back(std::move(report));

    auto device_info = CreateHidDeviceInfo(std::move(collection),
                                           /*max_input_report_size=*/1,
                                           /*max_output_report_size=*/0,
                                           /*max_feature_report_size=*/0);
    CreateConnection(device_info);

    TestFuture<bool, scoped_refptr<base::RefCountedBytes>, size_t> read_future;
    auto buffer = base::MakeRefCounted<base::RefCountedBytes>(
        std::vector<uint8_t>{kTestReportId});
    connection().SimulateInputReport(buffer);
    connection().Read(read_future.GetCallback());
    EXPECT_FALSE(read_future.IsReady());
    connection().Close();
  }
}

TEST_F(HidConnectionProtectedReportTest, OutputReportBufferTooLong) {
  constexpr uint8_t kTestReportId = 1;
  constexpr size_t kMaxOutputReportSize = 2;
  auto collection = mojom::HidCollectionInfo::New();
  collection->usage = mojom::HidUsageAndPage::New(mojom::kGenericDesktopGamePad,
                                                  mojom::kPageGenericDesktop);
  collection->collection_type = mojom::kHIDCollectionTypeApplication;
  collection->report_ids.push_back(kTestReportId);
  auto report = mojom::HidReportDescription::New();
  report->report_id = kTestReportId;
  collection->output_reports.push_back(std::move(report));

  auto device_info =
      CreateHidDeviceInfo(std::move(collection),
                          /*max_input_report_size=*/0, kMaxOutputReportSize,
                          /*max_feature_report_size=*/0);
  CreateConnection(device_info);

  // A buffer matching the maximum report size (1 byte report ID + 2 bytes data)
  // succeeds.
  {
    TestFuture<bool> write_future;
    auto valid_buffer = base::MakeRefCounted<base::RefCountedBytes>(
        std::vector<uint8_t>{kTestReportId, 0x01, 0x02});
    connection().Write(valid_buffer, write_future.GetCallback());
    EXPECT_TRUE(write_future.Get());
  }

  // A buffer exceeding the maximum report size (1 byte report ID + 3 bytes
  // data) fails.
  {
    TestFuture<bool> write_future;
    auto long_buffer = base::MakeRefCounted<base::RefCountedBytes>(
        std::vector<uint8_t>{kTestReportId, 0x01, 0x02, 0x03});
    connection().Write(long_buffer, write_future.GetCallback());
    EXPECT_FALSE(write_future.Get());
  }

  connection().Close();
}

TEST_F(HidConnectionProtectedReportTest,
       OutputReportBufferTooLongWithoutReportId) {
  constexpr size_t kMaxOutputReportSize = 2;
  auto collection = mojom::HidCollectionInfo::New();
  collection->usage = mojom::HidUsageAndPage::New(mojom::kGenericDesktopGamePad,
                                                  mojom::kPageGenericDesktop);
  collection->collection_type = mojom::kHIDCollectionTypeApplication;
  auto report = mojom::HidReportDescription::New();
  report->report_id = 0;
  collection->output_reports.push_back(std::move(report));

  auto device_info =
      CreateHidDeviceInfo(std::move(collection),
                          /*max_input_report_size=*/0, kMaxOutputReportSize,
                          /*max_feature_report_size=*/0);
  CreateConnection(device_info);

  // A buffer matching the maximum report size (1 byte report ID 0 + 2 bytes
  // data) succeeds.
  {
    TestFuture<bool> write_future;
    auto valid_buffer = base::MakeRefCounted<base::RefCountedBytes>(
        std::vector<uint8_t>{0, 0x01, 0x02});
    connection().Write(valid_buffer, write_future.GetCallback());
    EXPECT_TRUE(write_future.Get());
  }

  // A buffer exceeding the maximum report size (1 byte report ID 0 + 3 bytes
  // data) fails.
  {
    TestFuture<bool> write_future;
    auto long_buffer = base::MakeRefCounted<base::RefCountedBytes>(
        std::vector<uint8_t>{0, 0x01, 0x02, 0x03});
    connection().Write(long_buffer, write_future.GetCallback());
    EXPECT_FALSE(write_future.Get());
  }

  connection().Close();
}

TEST_F(HidConnectionProtectedReportTest, FeatureReportBufferTooLong) {
  constexpr uint8_t kTestReportId = 1;
  constexpr size_t kMaxFeatureReportSize = 2;
  auto collection = mojom::HidCollectionInfo::New();
  collection->usage = mojom::HidUsageAndPage::New(mojom::kGenericDesktopGamePad,
                                                  mojom::kPageGenericDesktop);
  collection->collection_type = mojom::kHIDCollectionTypeApplication;
  collection->report_ids.push_back(kTestReportId);
  auto report = mojom::HidReportDescription::New();
  report->report_id = kTestReportId;
  collection->feature_reports.push_back(std::move(report));

  auto device_info =
      CreateHidDeviceInfo(std::move(collection),
                          /*max_input_report_size=*/0,
                          /*max_output_report_size=*/0, kMaxFeatureReportSize);
  CreateConnection(device_info);

  // A buffer matching the maximum report size (1 byte report ID + 2 bytes data)
  // succeeds.
  {
    TestFuture<bool> send_feature_future;
    auto valid_buffer = base::MakeRefCounted<base::RefCountedBytes>(
        std::vector<uint8_t>{kTestReportId, 0x01, 0x02});
    connection().SendFeatureReport(valid_buffer,
                                   send_feature_future.GetCallback());
    EXPECT_TRUE(send_feature_future.Get());
  }

  // A buffer exceeding the maximum report size (1 byte report ID + 3 bytes
  // data) fails.
  {
    TestFuture<bool> send_feature_future;
    auto long_buffer = base::MakeRefCounted<base::RefCountedBytes>(
        std::vector<uint8_t>{kTestReportId, 0x01, 0x02, 0x03});
    connection().SendFeatureReport(long_buffer,
                                   send_feature_future.GetCallback());
    EXPECT_FALSE(send_feature_future.Get());
  }

  connection().Close();
}

TEST_F(HidConnectionProtectedReportTest,
       FeatureReportBufferTooLongFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kHidValidateFeatureReportSize);

  constexpr uint8_t kTestReportId = 1;
  constexpr size_t kMaxFeatureReportSize = 2;
  auto collection = mojom::HidCollectionInfo::New();
  collection->usage = mojom::HidUsageAndPage::New(mojom::kGenericDesktopGamePad,
                                                  mojom::kPageGenericDesktop);
  collection->collection_type = mojom::kHIDCollectionTypeApplication;
  collection->report_ids.push_back(kTestReportId);
  auto report = mojom::HidReportDescription::New();
  report->report_id = kTestReportId;
  collection->feature_reports.push_back(std::move(report));

  auto device_info =
      CreateHidDeviceInfo(std::move(collection),
                          /*max_input_report_size=*/0,
                          /*max_output_report_size=*/0, kMaxFeatureReportSize);
  CreateConnection(device_info);

  // When kHidValidateFeatureReportSize is disabled, an oversized buffer is
  // permitted.
  TestFuture<bool> send_feature_future;
  auto long_buffer = base::MakeRefCounted<base::RefCountedBytes>(
      std::vector<uint8_t>{kTestReportId, 0x01, 0x02, 0x03});
  connection().SendFeatureReport(long_buffer,
                                 send_feature_future.GetCallback());
  EXPECT_TRUE(send_feature_future.Get());

  connection().Close();
}

TEST_F(HidConnectionProtectedReportTest,
       FeatureReportBufferTooLongWithoutReportId) {
  constexpr size_t kMaxFeatureReportSize = 2;
  auto collection = mojom::HidCollectionInfo::New();
  collection->usage = mojom::HidUsageAndPage::New(mojom::kGenericDesktopGamePad,
                                                  mojom::kPageGenericDesktop);
  collection->collection_type = mojom::kHIDCollectionTypeApplication;
  auto report = mojom::HidReportDescription::New();
  report->report_id = 0;
  collection->feature_reports.push_back(std::move(report));

  auto device_info =
      CreateHidDeviceInfo(std::move(collection),
                          /*max_input_report_size=*/0,
                          /*max_output_report_size=*/0, kMaxFeatureReportSize);
  CreateConnection(device_info);

  // A buffer matching the maximum report size (1 byte report ID 0 + 2 bytes
  // data) succeeds.
  {
    TestFuture<bool> send_feature_future;
    auto valid_buffer = base::MakeRefCounted<base::RefCountedBytes>(
        std::vector<uint8_t>{0, 0x01, 0x02});
    connection().SendFeatureReport(valid_buffer,
                                   send_feature_future.GetCallback());
    EXPECT_TRUE(send_feature_future.Get());
  }

  // A buffer exceeding the maximum report size (1 byte report ID 0 + 3 bytes
  // data) fails.
  {
    TestFuture<bool> send_feature_future;
    auto long_buffer = base::MakeRefCounted<base::RefCountedBytes>(
        std::vector<uint8_t>{0, 0x01, 0x02, 0x03});
    connection().SendFeatureReport(long_buffer,
                                   send_feature_future.GetCallback());
    EXPECT_FALSE(send_feature_future.Get());
  }

  connection().Close();
}

TEST_F(HidConnectionProtectedReportTest,
       FeatureReportBufferTooLongWithoutReportIdFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kHidValidateFeatureReportSize);

  constexpr size_t kMaxFeatureReportSize = 2;
  auto collection = mojom::HidCollectionInfo::New();
  collection->usage = mojom::HidUsageAndPage::New(mojom::kGenericDesktopGamePad,
                                                  mojom::kPageGenericDesktop);
  collection->collection_type = mojom::kHIDCollectionTypeApplication;
  auto report = mojom::HidReportDescription::New();
  report->report_id = 0;
  collection->feature_reports.push_back(std::move(report));

  auto device_info =
      CreateHidDeviceInfo(std::move(collection),
                          /*max_input_report_size=*/0,
                          /*max_output_report_size=*/0, kMaxFeatureReportSize);
  CreateConnection(device_info);

  // When kHidValidateFeatureReportSize is disabled, an oversized buffer is
  // permitted.
  TestFuture<bool> send_feature_future;
  auto long_buffer = base::MakeRefCounted<base::RefCountedBytes>(
      std::vector<uint8_t>{0, 0x01, 0x02, 0x03});
  connection().SendFeatureReport(long_buffer,
                                 send_feature_future.GetCallback());
  EXPECT_TRUE(send_feature_future.Get());

  connection().Close();
}

}  // namespace device
