// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/digital_credentials/cross_device_transaction_impl.h"

#include <variant>

#include "base/functional/bind.h"
#include "base/test/bind.h"
#include "base/test/scoped_logging_settings.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "content/public/browser/cross_device_request_info.h"
#include "content/public/browser/digital_credentials_cross_device.h"
#include "device/bluetooth/bluetooth_adapter.h"
#include "device/bluetooth/bluetooth_adapter_factory.h"
#include "device/bluetooth/test/mock_bluetooth_adapter.h"
#include "device/fido/cable/v2_test_util.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

using testing::NiceMock;
using testing::Return;

namespace content::digital_credentials::cross_device {
namespace {

MATCHER_P(ContainsError, expected_error, "") {
  if (arg.has_value()) {
    *result_listener << "unexpected successful value";
    return false;
  }
  const auto* error =
      std::get_if<std::remove_const_t<decltype(expected_error)>>(&arg.error());
  if (!error) {
    *result_listener << "error of unexpected type";
    return false;
  }
  if (*error != expected_error) {
    *result_listener << "error had correct type but value "
                     << static_cast<int>(*error) << " when "
                     << static_cast<int>(expected_error) << " was wanted";
    return false;
  }
  return true;
}

class DigitalIdentityCrossDeviceTransactionTest
    : public ::testing::TestWithParam<RequestInfo::RequestType> {
 public:
  void SetUp() override {
    scoped_vmodule_.InitWithSwitches("device_event_log_impl=2");

    network_context_ = device::cablev2::NewMockTunnelServer(std::nullopt);
    mock_adapter_ =
        base::MakeRefCounted<NiceMock<device::MockBluetoothAdapter>>();
    device::BluetoothAdapterFactory::SetAdapterForTesting(mock_adapter_);
    bluetooth_values_for_testing_ =
        device::BluetoothAdapterFactory::Get()->InitGlobalOverrideValues();
    bluetooth_values_for_testing_->SetLESupported(true);
  }

 protected:
  static url::Origin origin() {
    const GURL url("https://example.com");
    return url::Origin::Create(url);
  }

  static base::Value request() {
    base::DictValue request_value;
    request_value.Set("foo", "bar");
    return base::Value(std::move(request_value));
  }
  RequestInfo::RequestType request_type() { return GetParam(); }

  void CreateTransaction() {
    transaction_ = Transaction::New(
        RequestInfo(request_type(), origin(), request()), qr_generator_key(),
        network_context_factory(), event_callback_.GetRepeatingCallback(),
        base::BindOnce(
            &DigitalIdentityCrossDeviceTransactionTest::OnTransactionDone,
            base::Unretained(this)));
  }

  void OnTransactionDone(base::expected<Response, Error> result) {
    transaction_.reset();
    callback_.SetValue(std::move(result));
  }

  static std::array<uint8_t, device::cablev2::kQRKeySize> qr_generator_key() {
    std::array<uint8_t, device::cablev2::kQRKeySize> key = {0};
    return key;
  }

  device::NetworkContextFactory network_context_factory() {
    return base::BindLambdaForTesting([&]() { return network_context_.get(); });
  }

  logging::ScopedVmoduleSwitches scoped_vmodule_;
  std::unique_ptr<device::BluetoothAdapterFactory::GlobalOverrideValues>
      bluetooth_values_for_testing_;
  std::unique_ptr<network::mojom::NetworkContext> network_context_;
  scoped_refptr<NiceMock<device::MockBluetoothAdapter>> mock_adapter_;
  base::test::TestFuture<base::expected<Response, Error>> callback_;
  base::test::TestFuture<Event> event_callback_;
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<Transaction> transaction_;
};

TEST_P(DigitalIdentityCrossDeviceTransactionTest, NoBle) {
  bluetooth_values_for_testing_->SetLESupported(false);

  CreateTransaction();
  EXPECT_THAT(callback_.Take(), ContainsError(SystemError::kNoBleSupport));
}

TEST_P(DigitalIdentityCrossDeviceTransactionTest, NoAdapter) {
  EXPECT_CALL(*mock_adapter_, IsPresent).WillRepeatedly(Return(false));

  CreateTransaction();
  // Callback should not have been called synchronously.
  EXPECT_FALSE(callback_.IsReady());
  EXPECT_THAT(callback_.Take(), ContainsError(SystemError::kNoBleSupport));
}

TEST_P(DigitalIdentityCrossDeviceTransactionTest, PermissionDenied) {
  EXPECT_CALL(*mock_adapter_, IsPresent).WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_adapter_, GetOsPermissionStatus)
      .WillRepeatedly(
          Return(device::BluetoothAdapter::PermissionStatus::kDenied));

  CreateTransaction();
  EXPECT_THAT(callback_.Take(), ContainsError(SystemError::kPermissionDenied));
}

TEST_P(DigitalIdentityCrossDeviceTransactionTest, NoPowerThenPowered) {
  EXPECT_CALL(*mock_adapter_, IsPresent).WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_adapter_, GetOsPermissionStatus)
      .WillRepeatedly(
          Return(device::BluetoothAdapter::PermissionStatus::kAllowed));
  EXPECT_CALL(*mock_adapter_, IsPowered).WillRepeatedly(Return(false));

  CreateTransaction();

  EXPECT_EQ(event_callback_.Take(), Event(SystemEvent::kBluetoothNotPowered));

  reinterpret_cast<TransactionImpl*>(transaction_.get())
      ->AdapterPoweredChanged(nullptr, /*powered=*/true);

  EXPECT_EQ(event_callback_.Take(), Event(SystemEvent::kReady));
}

TEST_P(DigitalIdentityCrossDeviceTransactionTest, NeedPermissionThenDenied) {
  EXPECT_CALL(*mock_adapter_, IsPresent).WillRepeatedly(Return(true));
  // Both FidoCableDiscovery and TransactionImpl will call
  // GetOsPermissionStatus() when getting the adapter. This is why it will be
  // called twice.
  EXPECT_CALL(*mock_adapter_, GetOsPermissionStatus)
      .WillRepeatedly(
          Return(device::BluetoothAdapter::PermissionStatus::kUndetermined));
  EXPECT_CALL(*mock_adapter_, IsPowered).WillRepeatedly(Return(true));

  device::BluetoothAdapter::RequestSystemPermissionCallback permission_callback;
  EXPECT_CALL(*mock_adapter_, RequestSystemPermission)
      .WillOnce(
          [&permission_callback](
              device::BluetoothAdapter::RequestSystemPermissionCallback
                  callback) { permission_callback = std::move(callback); });

  CreateTransaction();

  EXPECT_EQ(event_callback_.Take(), Event(SystemEvent::kNeedPermission));

  std::move(permission_callback)
      .Run(device::BluetoothAdapter::PermissionStatus::kDenied);

  EXPECT_THAT(callback_.Take(), ContainsError(SystemError::kPermissionDenied));
}

TEST_P(DigitalIdentityCrossDeviceTransactionTest, NeedPermissionThenGranted) {
  EXPECT_CALL(*mock_adapter_, IsPresent).WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_adapter_, GetOsPermissionStatus)
      .WillRepeatedly(
          Return(device::BluetoothAdapter::PermissionStatus::kUndetermined));
  EXPECT_CALL(*mock_adapter_, IsPowered).WillRepeatedly(Return(true));

  device::BluetoothAdapter::RequestSystemPermissionCallback permission_callback;
  EXPECT_CALL(*mock_adapter_, RequestSystemPermission)
      .WillOnce(
          [&permission_callback](
              device::BluetoothAdapter::RequestSystemPermissionCallback
                  callback) { permission_callback = std::move(callback); });

  CreateTransaction();

  EXPECT_EQ(event_callback_.Take(), Event(SystemEvent::kNeedPermission));

  std::move(permission_callback)
      .Run(device::BluetoothAdapter::PermissionStatus::kAllowed);

  EXPECT_EQ(event_callback_.Take(), Event(SystemEvent::kReady));
}

TEST_P(DigitalIdentityCrossDeviceTransactionTest,
       BleTurnedOffDuringTransaction) {
  EXPECT_CALL(*mock_adapter_, IsPresent).WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_adapter_, GetOsPermissionStatus)
      .WillRepeatedly(
          Return(device::BluetoothAdapter::PermissionStatus::kAllowed));
  EXPECT_CALL(*mock_adapter_, IsPowered).WillRepeatedly(Return(true));

  CreateTransaction();

  EXPECT_EQ(event_callback_.Take(), Event(SystemEvent::kReady));

  reinterpret_cast<TransactionImpl*>(transaction_.get())
      ->AdapterPoweredChanged(mock_adapter_.get(), /*powered=*/false);

  // The callback should not have been run yet because it was posted to the task
  // runner. This verifies the fix for the synchronous destruction crash.
  EXPECT_FALSE(callback_.IsReady());

  EXPECT_THAT(callback_.Take(), ContainsError(SystemError::kLostPower));
  EXPECT_EQ(transaction_, nullptr);
}

TEST_P(DigitalIdentityCrossDeviceTransactionTest,
       DestroyedInNeedPermissionEventCallback) {
  class DeferredInitMockBluetoothAdapter
      : public NiceMock<device::MockBluetoothAdapter> {
   public:
    bool IsInitialized() const override { return initialized_; }

    void Initialize(base::OnceClosure callback) override {
      init_callback_ = std::move(callback);
    }

    void CompleteInitialization() {
      initialized_ = true;
      std::move(init_callback_).Run();
    }

   protected:
    ~DeferredInitMockBluetoothAdapter() override = default;

   private:
    bool initialized_ = false;
    base::OnceClosure init_callback_;
  };

  auto deferred_adapter =
      base::MakeRefCounted<DeferredInitMockBluetoothAdapter>();
  EXPECT_CALL(*deferred_adapter, IsPresent).WillRepeatedly(Return(true));
  EXPECT_CALL(*deferred_adapter, GetOsPermissionStatus)
      .WillRepeatedly(
          Return(device::BluetoothAdapter::PermissionStatus::kUndetermined));
  EXPECT_CALL(*deferred_adapter, RequestSystemPermission).Times(0);
  device::BluetoothAdapterFactory::SetAdapterForTesting(deferred_adapter);

  bool need_permission_received = false;
  transaction_ = Transaction::New(
      RequestInfo(request_type(), origin(), request()), qr_generator_key(),
      network_context_factory(), base::BindLambdaForTesting([&](Event event) {
        if (event == Event(SystemEvent::kNeedPermission)) {
          need_permission_received = true;
          transaction_.reset();
        }
      }),
      callback_.GetCallback());
  ASSERT_NE(transaction_, nullptr);

  deferred_adapter->CompleteInitialization();

  EXPECT_TRUE(need_permission_received);
  EXPECT_EQ(transaction_, nullptr);
  EXPECT_FALSE(callback_.IsReady());
}

INSTANTIATE_TEST_SUITE_P(,
                         DigitalIdentityCrossDeviceTransactionTest,
                         ::testing::Values(RequestInfo::RequestType::kGet,
                                           RequestInfo::RequestType::kCreate));

}  // namespace
}  // namespace content::digital_credentials::cross_device
