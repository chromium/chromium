// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/bluetooth/web_bluetooth_service_impl.h"

#include <optional>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/observer_list.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "content/browser/bluetooth/bluetooth_adapter_factory_wrapper.h"
#include "content/browser/bluetooth/bluetooth_allowed_devices.h"
#include "content/browser/bluetooth/bluetooth_blocklist.h"
#include "content/browser/bluetooth/web_bluetooth_pairing_manager.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/browser/bluetooth_delegate.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_web_contents_factory.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "device/bluetooth/public/cpp/bluetooth_uuid.h"
#include "device/bluetooth/test/mock_bluetooth_adapter.h"
#include "device/bluetooth/test/mock_bluetooth_device.h"
#include "device/bluetooth/test/mock_bluetooth_gatt_characteristic.h"
#include "device/bluetooth/test/mock_bluetooth_gatt_connection.h"
#include "device/bluetooth/test/mock_bluetooth_gatt_descriptor.h"
#include "device/bluetooth/test/mock_bluetooth_gatt_notify_session.h"
#include "device/bluetooth/test/mock_bluetooth_gatt_service.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "mojo/public/cpp/test_support/fake_message_dispatch_context.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/bluetooth/web_bluetooth.mojom.h"

namespace content {

namespace {

using ::base::test::TestFuture;
using ::blink::mojom::WebBluetoothCharacteristicClient;
using ::blink::mojom::WebBluetoothGATTQueryQuantity;
using ::blink::mojom::WebBluetoothRemoteGATTCharacteristicPtr;
using ::blink::mojom::WebBluetoothRemoteGATTServicePtr;
using ::blink::mojom::WebBluetoothResult;
using ::blink::mojom::WebBluetoothService;
using RemoteCharacteristicStartNotificationsCallback = ::blink::mojom::
    WebBluetoothService::RemoteCharacteristicStartNotificationsCallback;
using ::device::BluetoothDevice;
using ::device::BluetoothGattService;
using ::device::BluetoothRemoteGattCharacteristic;
using ::device::BluetoothRemoteGattService;
using ::device::BluetoothUUID;
using ::device::MockBluetoothAdapter;
using ::device::MockBluetoothDevice;
using ::device::MockBluetoothGattCharacteristic;
using ::device::MockBluetoothGattNotifySession;
using ::device::MockBluetoothGattService;
using ::testing::_;
using ::testing::Mock;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::WithParamInterface;

using PromptEventCallback =
    base::OnceCallback<void(BluetoothScanningPrompt::Event)>;
using WatchAdvertisementsForDeviceCallback =
    base::OnceCallback<void(WebBluetoothResult)>;

// Plain data struct for fake bluetooth device.
struct BluetoothDeviceBundleData {
  std::string_view service_id;
  std::string_view chracteristic_id;
  device::BluetoothUUID service_uuid;
  device::BluetoothUUID chracteristic_uuid;
  BluetoothRemoteGattCharacteristic::Properties characteristic_properties;
};

constexpr BluetoothRemoteGattCharacteristic::Properties
    kTestCharacteristicProperties =
        BluetoothRemoteGattCharacteristic::PROPERTY_BROADCAST |
        BluetoothRemoteGattCharacteristic::PROPERTY_READ |
        BluetoothRemoteGattCharacteristic::PROPERTY_INDICATE;

// Constants for battery service fake bluetooth device.
const char kBatteryServiceUUIDString[] = "0000180f-0000-1000-8000-00805f9b34fb";
constexpr char kBatteryServiceId[] = "battery_service_id";
constexpr char kBatteryLevelCharacteristicId[] = "battery_level_id";
const device::BluetoothUUID kBatteryServiceUUID(kBatteryServiceUUIDString);
const device::BluetoothUUID kBatteryLevelCharacteristicUUID(
    "00002a19-0000-1000-8000-00805f9b34fb");
const device::BluetoothUUID kCharacteristicUserDescriptionDescriptorUUID(
    "00002901-0000-1000-8000-00805f9b34fb");
const BluetoothDeviceBundleData battery_device_bundle_data = {
    kBatteryServiceId, kBatteryLevelCharacteristicId, kBatteryServiceUUID,
    kBatteryLevelCharacteristicUUID, kTestCharacteristicProperties};

// Constants for heart rate service fake bluetooth device.
const char kHeartRateServiceUUIDString[] =
    "0000180d-0000-1000-8000-00805f9b34fb";
constexpr char kHeartRateServiceId[] = "heart_rate_service_id";
constexpr char kHeartRateMeasurementCharacteristicId[] =
    "heart_rate_measurement_id";
const device::BluetoothUUID kHeartRateServiceUUID(kHeartRateServiceUUIDString);
const device::BluetoothUUID kHeartRateMeasurementCharacteristicUUID(
    "00002a37-0000-1000-8000-00805f9b34fb");
const BluetoothDeviceBundleData heart_rate_device_bundle_data = {
    kHeartRateServiceId, kHeartRateMeasurementCharacteristicId,
    kHeartRateServiceUUID, kHeartRateMeasurementCharacteristicUUID,
    kTestCharacteristicProperties};

class MockWebBluetoothPairingManager : public WebBluetoothPairingManager {
 public:
  MockWebBluetoothPairingManager() = default;
  MockWebBluetoothPairingManager(const MockWebBluetoothPairingManager&) =
      delete;
  MockWebBluetoothPairingManager& operator=(
      const MockWebBluetoothPairingManager&) = delete;
  ~MockWebBluetoothPairingManager() override = default;

  MOCK_METHOD2(PairForCharacteristicReadValue,
               void(const std::string& characteristic_instance_id,
                    blink::mojom::WebBluetoothService::
                        RemoteCharacteristicReadValueCallback read_callback));
  MOCK_METHOD4(PairForCharacteristicWriteValue,
               void(const std::string& characteristic_instance_id,
                    const std::vector<uint8_t>& value,
                    blink::mojom::WebBluetoothWriteType write_type,
                    blink::mojom::WebBluetoothService::
                        RemoteCharacteristicWriteValueCallback callback));
  MOCK_METHOD2(
      PairForDescriptorReadValue,
      void(const std::string& descriptor_instance_id,
           blink::mojom::WebBluetoothService::RemoteDescriptorReadValueCallback
               read_callback));
  MOCK_METHOD3(
      PairForDescriptorWriteValue,
      void(const std::string& descriptor_instance_id,
           const std::vector<uint8_t>& value,
           blink::mojom::WebBluetoothService::RemoteDescriptorWriteValueCallback
               callback));
  MOCK_METHOD3(
      PairForCharacteristicStartNotifications,
      void(const std::string& characteristic_instance_id,
           mojo::AssociatedRemote<
               blink::mojom::WebBluetoothCharacteristicClient> client,
           blink::mojom::WebBluetoothService::
               RemoteCharacteristicStartNotificationsCallback callback));
  MOCK_METHOD(void, CancelPendingPairings, (), (override));
};

class FakeBluetoothScanningPrompt : public BluetoothScanningPrompt {
 public:
  explicit FakeBluetoothScanningPrompt(
      PromptEventCallback prompt_event_callback)
      : prompt_event_callback_(std::move(prompt_event_callback)) {}
  ~FakeBluetoothScanningPrompt() override = default;

  // Move-only class.
  FakeBluetoothScanningPrompt(const FakeBluetoothScanningPrompt&) = delete;
  FakeBluetoothScanningPrompt& operator=(const FakeBluetoothScanningPrompt&) =
      delete;

  void RunPromptEventCallback(Event event) {
    if (prompt_event_callback_.is_null()) {
      FAIL() << "prompt_event_callback_ is not set";
    }
    std::move(prompt_event_callback_).Run(event);
  }

 private:
  PromptEventCallback prompt_event_callback_;
};

class FakeWebBluetoothCharacteristicClient : WebBluetoothCharacteristicClient {
 public:
  mojo::PendingAssociatedRemote<WebBluetoothCharacteristicClient>
  BindNewEndpointClientAndPassRemote() {
    receiver_.reset();
    return receiver_.BindNewEndpointAndPassDedicatedRemote();
  }

 protected:
  // WebBluetoothCharacteristicClient implementation:
  void RemoteCharacteristicValueChanged(
      base::span<const uint8_t> value) override {
    NOTREACHED();
  }

 private:
  mojo::AssociatedReceiver<WebBluetoothCharacteristicClient> receiver_{this};
};

class RecordingWebBluetoothCharacteristicClient
    : public WebBluetoothCharacteristicClient {
 public:
  RecordingWebBluetoothCharacteristicClient() = default;
  ~RecordingWebBluetoothCharacteristicClient() override = default;

  mojo::PendingAssociatedRemote<WebBluetoothCharacteristicClient>
  BindNewEndpointClientAndPassRemote() {
    receiver_.reset();
    return receiver_.BindNewEndpointAndPassDedicatedRemote();
  }

  const std::vector<std::vector<uint8_t>>& received_values() const {
    return received_values_;
  }

  void SetValueChangeCallback(base::RepeatingClosure callback) {
    value_change_callback_ = std::move(callback);
  }

 protected:
  // WebBluetoothCharacteristicClient implementation:
  void RemoteCharacteristicValueChanged(
      base::span<const uint8_t> value) override {
    received_values_.emplace_back(value.begin(), value.end());
    if (value_change_callback_) {
      value_change_callback_.Run();
    }
  }

 private:
  mojo::AssociatedReceiver<WebBluetoothCharacteristicClient> receiver_{this};
  std::vector<std::vector<uint8_t>> received_values_;
  base::RepeatingClosure value_change_callback_;
};

class FakeWebBluetoothServerClient
    : public blink::mojom::WebBluetoothServerClient {
 public:
  FakeWebBluetoothServerClient() = default;
  ~FakeWebBluetoothServerClient() override = default;

  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothServerClient>
  BindNewEndpointAndPassRemote() {
    receiver_.reset();
    return receiver_.BindNewEndpointAndPassDedicatedRemote();
  }

  bool disconnected() const { return disconnected_; }

  void SetDisconnectedCallback(base::OnceClosure callback) {
    disconnected_callback_ = std::move(callback);
  }

  void SetPipeDisconnectCallback(base::OnceClosure callback) {
    receiver_.set_disconnect_handler(std::move(callback));
  }

  std::optional<uint16_t> max_write_without_response_size() const {
    return max_write_without_response_size_;
  }

  void set_max_write_without_response_size_callback(
      base::OnceClosure callback) {
    max_write_without_response_size_callback_ = std::move(callback);
  }

 private:
  // blink::mojom::WebBluetoothServerClient:
  void GATTServerDisconnected() override {
    disconnected_ = true;
    if (disconnected_callback_) {
      std::move(disconnected_callback_).Run();
    }
  }

  void MaxWriteWithoutResponseSizeChanged(
      uint16_t max_write_without_response_size) override {
    max_write_without_response_size_ = max_write_without_response_size;
    if (max_write_without_response_size_callback_) {
      std::move(max_write_without_response_size_callback_).Run();
    }
  }

  mojo::AssociatedReceiver<blink::mojom::WebBluetoothServerClient> receiver_{
      this};
  bool disconnected_ = false;
  base::OnceClosure disconnected_callback_;
  std::optional<uint16_t> max_write_without_response_size_;
  base::OnceClosure max_write_without_response_size_callback_;
};

class FakeBluetoothAdapter : public device::MockBluetoothAdapter {
 public:
  FakeBluetoothAdapter() = default;

  // Move-only class.
  FakeBluetoothAdapter(const FakeBluetoothAdapter&) = delete;
  FakeBluetoothAdapter& operator=(const FakeBluetoothAdapter&) = delete;

  // device::BluetoothAdapter:
  void StartScanWithFilter(
      std::unique_ptr<device::BluetoothDiscoveryFilter> discovery_filter,
      DiscoverySessionResultCallback callback) override {
    // PostTask here to simulate fake adapter return start discovery result
    // asynchronously.
    base::OnceClosure task = base::BindOnce(
        std::move(callback), is_start_scan_result_error_, start_scan_result_);
    if (on_start_scan_complete_) {
      task = std::move(task).Then(std::move(on_start_scan_complete_));
    }
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(task));
  }

  void AddObserver(BluetoothAdapter::Observer* observer) override {
    observer_ = observer;
  }

  void RemoveObserver(BluetoothAdapter::Observer* observer) override {
    if (observer_ == observer) {
      observer_ = nullptr;
    }
  }

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_APPLE) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
  void NotifyDeviceMTUChanged(BluetoothDevice* device, uint16_t mtu) {
    ASSERT_TRUE(observer_);
    observer_->DeviceMTUChanged(this, device, mtu);
  }
#endif

  BluetoothDevice* GetDevice(const std::string& address) override {
    for (auto& device : mock_devices_) {
      if (device->GetAddress() == address) {
        return device.get();
      }
    }
    return nullptr;
  }

  void SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome result) {
    start_scan_result_ = result;
    is_start_scan_result_error_ =
        result == device::UMABluetoothDiscoverySessionOutcome::SUCCESS ? false
                                                                       : true;
  }

  void SetOnStartScanCompleteCallback(base::OnceClosure callback) {
    on_start_scan_complete_ = std::move(callback);
  }

 private:
  ~FakeBluetoothAdapter() override = default;

  raw_ptr<BluetoothAdapter::Observer> observer_ = nullptr;

  // Inputs for `DiscoverySessionResultCallback`.
  bool is_start_scan_result_error_;
  device::UMABluetoothDiscoverySessionOutcome start_scan_result_;
  base::OnceClosure on_start_scan_complete_;
};

class FakeBluetoothGattService : public NiceMock<MockBluetoothGattService> {
 public:
  FakeBluetoothGattService(MockBluetoothDevice* device,
                           const std::string& identifier,
                           const device::BluetoothUUID& uuid)
      : NiceMock<MockBluetoothGattService>(device,
                                           identifier,
                                           uuid,
                                           /*is_primary=*/true) {}
};

class FakeBluetoothDevice : public NiceMock<MockBluetoothDevice> {
 public:
  explicit FakeBluetoothDevice(MockBluetoothAdapter* adapter)
      : NiceMock<MockBluetoothDevice>(adapter,
                                      /*bluetooth_class=*/0,
                                      /*name=*/"device with battery",
                                      /*address=*/"00:00:01",
                                      /*paired=*/false,
                                      /*connected=*/true) {
    ON_CALL(*this, CreateGattConnection)
        .WillByDefault([this](GattConnectionCallback callback,
                              std::optional<device::BluetoothUUID>) {
          std::move(callback).Run(
              std::make_unique<NiceMock<device::MockBluetoothGattConnection>>(
                  base::WrapRefCounted(adapter_), GetAddress()),
              /*error_code=*/std::nullopt);
        });
  }

  bool IsGattServicesDiscoveryComplete() const override {
    return gatt_services_discovery_complete_;
  }

  std::vector<BluetoothRemoteGattService*> GetGattServices() const override {
    return GetMockServices();
  }

  BluetoothRemoteGattService* GetGattService(
      const std::string& identifier) const override {
    return GetMockService(identifier);
  }

  std::optional<uint16_t> GetMtu() const override { return mtu_; }

  void SetMtu(std::optional<uint16_t> mtu) { mtu_ = mtu; }

 private:
  std::optional<uint16_t> mtu_;
};

class FakeBluetoothCharacteristic
    : public NiceMock<MockBluetoothGattCharacteristic> {
 public:
  FakeBluetoothCharacteristic(MockBluetoothGattService* service,
                              const std::string& identifier,
                              const device::BluetoothUUID& uuid,
                              Properties properties,
                              Permissions permissions)
      : NiceMock<MockBluetoothGattCharacteristic>(service,
                                                  identifier,
                                                  uuid,
                                                  properties,
                                                  permissions) {}

  void StartNotifySession(NotifySessionCallback callback,
                          ErrorCallback error_callback) override {
    if (defer_next_start_notification_) {
      defer_next_start_notification_ = false;
      DCHECK(deferred_start_notification_callback_.is_null());
      DCHECK(deferred_start_notification_error_callback_.is_null());
      deferred_start_notification_callback_ = std::move(callback);
      deferred_start_notification_error_callback_ = std::move(error_callback);
      return;
    }

    std::move(callback).Run(
        std::make_unique<MockBluetoothGattNotifySession>(GetWeakPtr()));
  }

  void ResumeDeferredStartNotification() {
    if (notification_start_error_code_.has_value()) {
      deferred_start_notification_callback_.Reset();
      std::move(deferred_start_notification_error_callback_)
          .Run(notification_start_error_code_.value());
    } else {
      deferred_start_notification_error_callback_.Reset();
      std::move(deferred_start_notification_callback_)
          .Run(std::make_unique<MockBluetoothGattNotifySession>(GetWeakPtr()));
    }
  }

  void DeferNextStartNotification(
      std::optional<BluetoothGattService::GattErrorCode> error_code) {
    defer_next_start_notification_ = true;
    notification_start_error_code_ = error_code;
  }

 private:
  bool defer_next_start_notification_ = false;
  std::optional<BluetoothGattService::GattErrorCode>
      notification_start_error_code_;
  NotifySessionCallback deferred_start_notification_callback_;
  ErrorCallback deferred_start_notification_error_callback_;
};

class WebContentsDestroyingChooser : public BluetoothChooser {
 public:
  explicit WebContentsDestroyingChooser(base::OnceClosure on_destroy)
      : on_destroy_(std::move(on_destroy)) {}
  WebContentsDestroyingChooser(const WebContentsDestroyingChooser&) = delete;
  WebContentsDestroyingChooser& operator=(const WebContentsDestroyingChooser&) =
      delete;
  ~WebContentsDestroyingChooser() override {
    if (on_destroy_) {
      std::move(on_destroy_).Run();
    }
  }

 private:
  base::OnceClosure on_destroy_;
};

class WebContentsDestroyingScanningPrompt : public BluetoothScanningPrompt {
 public:
  explicit WebContentsDestroyingScanningPrompt(base::OnceClosure on_destroy)
      : on_destroy_(std::move(on_destroy)) {}
  WebContentsDestroyingScanningPrompt(
      const WebContentsDestroyingScanningPrompt&) = delete;
  WebContentsDestroyingScanningPrompt& operator=(
      const WebContentsDestroyingScanningPrompt&) = delete;
  ~WebContentsDestroyingScanningPrompt() override {
    if (on_destroy_) {
      std::move(on_destroy_).Run();
    }
  }

 private:
  base::OnceClosure on_destroy_;
};

// Completes StopScan asynchronously, like a real adapter, so a later
// StartDiscoverySession can proceed.
void PostStopScanSuccess(
    device::BluetoothAdapter::DiscoverySessionResultCallback callback) {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(std::move(callback), /*is_error=*/false,
                     device::UMABluetoothDiscoverySessionOutcome::SUCCESS));
}

class TestBluetoothDelegate : public BluetoothDelegate {
 public:
  using RunBluetoothChooserCallback =
      base::RepeatingCallback<std::unique_ptr<BluetoothChooser>(
          RenderFrameHost*,
          const BluetoothChooser::EventHandler&)>;
  using ShowBluetoothScanningPromptCallback =
      base::RepeatingCallback<std::unique_ptr<BluetoothScanningPrompt>(
          RenderFrameHost*,
          const BluetoothScanningPrompt::EventHandler&)>;

  TestBluetoothDelegate() = default;
  ~TestBluetoothDelegate() override = default;
  TestBluetoothDelegate(const TestBluetoothDelegate&) = delete;
  TestBluetoothDelegate& operator=(const TestBluetoothDelegate&) = delete;

  // BluetoothDelegate:
  void AddFramePermissionObserver(FramePermissionObserver* observer) override {
    observer_list_.AddObserver(observer);
  }

  void RemoveFramePermissionObserver(
      FramePermissionObserver* observer) override {
    observer_list_.RemoveObserver(observer);
  }

  void RevokePermission(const url::Origin& origin) {
    for (auto& observer : observer_list_) {
      observer.OnPermissionRevoked(origin);
    }
  }

  std::unique_ptr<BluetoothChooser> RunBluetoothChooser(
      RenderFrameHost* frame,
      const BluetoothChooser::EventHandler& event_handler) override {
    if (run_bluetooth_chooser_callback_) {
      return run_bluetooth_chooser_callback_.Run(frame, event_handler);
    }
    return nullptr;
  }

  void set_run_bluetooth_chooser_callback(
      RunBluetoothChooserCallback callback) {
    run_bluetooth_chooser_callback_ = std::move(callback);
  }

  std::unique_ptr<BluetoothScanningPrompt> ShowBluetoothScanningPrompt(
      RenderFrameHost* frame,
      const BluetoothScanningPrompt::EventHandler& event_handler) override {
    if (show_bluetooth_scanning_prompt_callback_) {
      return show_bluetooth_scanning_prompt_callback_.Run(frame, event_handler);
    }
    auto prompt =
        std::make_unique<FakeBluetoothScanningPrompt>(std::move(event_handler));
    prompt_ = prompt.get();
    return std::move(prompt);
  }

  void set_show_bluetooth_scanning_prompt_callback(
      ShowBluetoothScanningPromptCallback callback) {
    show_bluetooth_scanning_prompt_callback_ = std::move(callback);
  }

  void ShowDevicePairPrompt(content::RenderFrameHost* frame,
                            const std::u16string& device_identifier,
                            PairPromptCallback callback,
                            PairingKind pairing_kind,
                            const std::optional<std::u16string>& pin) override {
    std::move(callback).Run(PairPromptResult(PairPromptStatus::kCancelled));
  }

  blink::WebBluetoothDeviceId GetWebBluetoothDeviceId(
      RenderFrameHost* frame,
      const std::string& device_address) override {
    auto it = address_to_id_map_.find(device_address);
    if (it != address_to_id_map_.end()) {
      return it->second;
    }
    return blink::WebBluetoothDeviceId();
  }

  std::string GetDeviceAddress(
      RenderFrameHost* frame,
      const blink::WebBluetoothDeviceId& device_id) override {
    auto it = id_to_address_map_.find(device_id);
    if (it != id_to_address_map_.end()) {
      return it->second;
    }
    return std::string();
  }

  bool HasDevicePermission(
      RenderFrameHost* frame,
      const blink::WebBluetoothDeviceId& device_id) override {
    return has_device_permission_;
  }

  void set_has_device_permission(bool value) {
    has_device_permission_ = value;
  }

  bool IsAllowedToAccessService(RenderFrameHost* frame,
                                const blink::WebBluetoothDeviceId& device_id,
                                const device::BluetoothUUID& service) override {
    return has_device_permission_;
  }

  bool IsAllowedToAccessAtLeastOneService(
      RenderFrameHost* frame,
      const blink::WebBluetoothDeviceId& device_id) override {
    return has_device_permission_;
  }

  std::vector<blink::mojom::WebBluetoothDevicePtr> GetPermittedDevices(
      RenderFrameHost* frame) override {
    if (!has_device_permission_) {
      return {};
    }
    std::vector<blink::mojom::WebBluetoothDevicePtr> devices;
    for (const auto& [address, id] : address_to_id_map_) {
      auto device = blink::mojom::WebBluetoothDevice::New();
      device->id = id;
      devices.push_back(std::move(device));
    }
    return devices;
  }

  void AddDevice(const std::string& address,
                 const blink::WebBluetoothDeviceId& device_id) {
    address_to_id_map_[address] = device_id;
    id_to_address_map_[device_id] = address;
  }

  bool MayUseBluetooth(RenderFrameHost* frame) override {
    return may_use_bluetooth_;
  }

  void set_may_use_bluetooth(bool value) { may_use_bluetooth_ = value; }

  AllowWebBluetoothResult AllowWebBluetooth(
      content::BrowserContext* browser_context,
      const url::Origin& requesting_origin,
      const url::Origin& embedding_origin) override {
    return allow_web_bluetooth_;
  }

  void set_allow_web_bluetooth(AllowWebBluetoothResult value) {
    allow_web_bluetooth_ = value;
  }

  void RunBluetoothScanningPromptEventCallback(
      BluetoothScanningPrompt::Event event) {
    if (!prompt_) {
      FAIL() << "ShowBluetoothScanningPrompt must be called before "
             << __func__;
    }
    prompt_->RunPromptEventCallback(event);
  }

 private:
  bool has_device_permission_ = false;
  bool may_use_bluetooth_ = true;
  AllowWebBluetoothResult allow_web_bluetooth_ =
      AllowWebBluetoothResult::kAllow;
  raw_ptr<FakeBluetoothScanningPrompt, AcrossTasksDanglingUntriaged> prompt_ =
      nullptr;
  base::ObserverList<FramePermissionObserver> observer_list_;
  std::map<std::string, blink::WebBluetoothDeviceId> address_to_id_map_;
  std::map<blink::WebBluetoothDeviceId, std::string> id_to_address_map_;
  RunBluetoothChooserCallback run_bluetooth_chooser_callback_;
  ShowBluetoothScanningPromptCallback show_bluetooth_scanning_prompt_callback_;
};

class TestContentBrowserClient : public ContentBrowserClient {
 public:
  TestContentBrowserClient() = default;
  ~TestContentBrowserClient() override = default;
  TestContentBrowserClient(const TestContentBrowserClient&) = delete;
  TestContentBrowserClient& operator=(const TestContentBrowserClient&) = delete;

  TestBluetoothDelegate* bluetooth_delegate() { return &bluetooth_delegate_; }

 protected:
  // ChromeContentBrowserClient:
  BluetoothDelegate* GetBluetoothDelegate() override {
    return &bluetooth_delegate_;
  }

 private:
  TestBluetoothDelegate bluetooth_delegate_;
};

class FakeWebBluetoothAdvertisementClient
    : blink::mojom::WebBluetoothAdvertisementClient {
 public:
  FakeWebBluetoothAdvertisementClient() = default;
  ~FakeWebBluetoothAdvertisementClient() override = default;

  // Move-only class.
  FakeWebBluetoothAdvertisementClient(
      const FakeWebBluetoothAdvertisementClient&) = delete;
  FakeWebBluetoothAdvertisementClient& operator=(
      const FakeWebBluetoothAdvertisementClient&) = delete;

  // blink::mojom::WebBluetoothAdvertisementClient:
  void AdvertisingEvent(
      blink::mojom::WebBluetoothAdvertisingEventPtr event) override {}

  void BindReceiver(mojo::PendingAssociatedReceiver<
                    blink::mojom::WebBluetoothAdvertisementClient> receiver) {
    receiver_.Bind(std::move(receiver));
    receiver_.set_disconnect_handler(
        base::BindOnce(&FakeWebBluetoothAdvertisementClient::OnConnectionError,
                       base::Unretained(this)));
  }

  void OnConnectionError() { on_connection_error_called_ = true; }

  bool on_connection_error_called() { return on_connection_error_called_; }

 private:
  mojo::AssociatedReceiver<blink::mojom::WebBluetoothAdvertisementClient>
      receiver_{this};
  bool on_connection_error_called_ = false;
};

// A collection of Bluetooth objects which present related
// device/service/characteristic/AdvertisementClient instances for
// device level testing.
class FakeBluetoothDeviceBundle {
 public:
  explicit FakeBluetoothDeviceBundle(
      scoped_refptr<FakeBluetoothAdapter> adapter,
      BluetoothDeviceBundleData bundle_data)
      : adapter_(std::move(adapter)) {
    auto device = std::make_unique<FakeBluetoothDevice>(adapter_.get());
    device_ = device.get();

    auto service = std::make_unique<FakeBluetoothGattService>(
        device.get(), bundle_data.service_id.data(), bundle_data.service_uuid);
    service_ = service.get();

    auto characteristic = std::make_unique<FakeBluetoothCharacteristic>(
        service_, bundle_data.chracteristic_id.data(),
        bundle_data.chracteristic_uuid, bundle_data.characteristic_properties,
        BluetoothRemoteGattCharacteristic::PERMISSION_NONE);
    characteristic_ = characteristic.get();
    service->AddMockCharacteristic(std::move(characteristic));
    device->AddMockService(std::move(service));
    adapter_->AddMockDevice(std::move(device));
    advertisement_client_ =
        std::make_unique<FakeWebBluetoothAdvertisementClient>();
  }

  FakeBluetoothDeviceBundle& operator=(const FakeBluetoothDeviceBundle&) =
      delete;

  FakeBluetoothDevice& device() { return *device_; }

  FakeBluetoothGattService& service() { return *service_; }

  FakeBluetoothCharacteristic& characteristic() { return *characteristic_; }

  FakeWebBluetoothAdvertisementClient& advertisement_client() {
    return *advertisement_client_;
  }

 private:
  scoped_refptr<FakeBluetoothAdapter> adapter_;
  raw_ptr<FakeBluetoothDevice> device_ = nullptr;
  raw_ptr<FakeBluetoothGattService> service_ = nullptr;
  raw_ptr<FakeBluetoothCharacteristic> characteristic_ = nullptr;
  std::unique_ptr<FakeWebBluetoothAdvertisementClient> advertisement_client_;
};

}  // namespace

class WebBluetoothServiceImplTest : public RenderViewHostImplTestHarness,
                                    public WithParamInterface<bool> {
 public:
  WebBluetoothServiceImplTest() = default;
  ~WebBluetoothServiceImplTest() override = default;

  // Move-only class.
  WebBluetoothServiceImplTest(const WebBluetoothServiceImplTest&) = delete;
  WebBluetoothServiceImplTest& operator=(const WebBluetoothServiceImplTest&) =
      delete;

  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();

    // Set up an adapter.
    adapter_ = base::MakeRefCounted<FakeBluetoothAdapter>();
    EXPECT_CALL(*adapter_, IsPresent()).WillRepeatedly(Return(true));
    BluetoothAdapterFactoryWrapper::Get().SetBluetoothAdapterOverride(adapter_);
    battery_device_bundle_ = std::make_unique<FakeBluetoothDeviceBundle>(
        adapter_, battery_device_bundle_data);

    heart_rate_device_bundle_ = std::make_unique<FakeBluetoothDeviceBundle>(
        adapter_, heart_rate_device_bundle_data);

    // Hook up the test bluetooth delegate.
    old_browser_client_ = SetBrowserClientForTesting(&browser_client_);

    contents()->GetPrimaryMainFrame()->InitializeRenderFrameIfNeeded();

    // Navigate to a URL so that WebBluetoothServiceImpl::GetOrigin() returns a
    // valid origin. This is required when checking for Bluetooth permissions.
    constexpr char kTestURL[] = "https://my-battery-level.com";
    NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                      GURL(kTestURL));

    // Simulate a frame connected to a bluetooth service.
    mojo::PendingReceiver<blink::mojom::WebBluetoothService> receiver =
        service_.BindNewPipeAndPassReceiver();
    service_ptr_ = WebBluetoothServiceImpl::CreateForTesting(
        contents()->GetPrimaryMainFrame(), std::move(receiver));

    // GetAvailability connects the Web Bluetooth service to the adapter. Call
    // it twice in parallel to exercise what happens when multiple requests to
    // acquire the BluetoothAdapter are in flight.
    TestFuture<bool> future_1;
    TestFuture<bool> future_2;
    service_ptr_->GetAvailability(future_1.GetCallback());
    service_ptr_->GetAvailability(future_2.GetCallback());
    // Use Wait() instead of Get() because we don't care about the result.
    EXPECT_TRUE(future_1.Wait());
    EXPECT_TRUE(future_2.Wait());

    // WebBluetoothServiceImpl assumes one of GetDevices, RequestDevice, or
    // RequestScanningStart will be called before device objects and their IDs
    // are available. This assumption may be violated in tests when a simulated
    // device is added and its IDs are used to invoke service methods without
    // first invoking one of the entry point methods.
    //
    // To satisfy this requirement, call GetDevices before the test case runs.
    TestFuture<std::vector<blink::mojom::WebBluetoothDevicePtr>>
        get_devices_future;
    service_ptr_->GetDevices(get_devices_future.GetCallback());
    ASSERT_TRUE(get_devices_future.IsReady());
  }

  void TearDown() override {
    adapter_.reset();
    battery_device_bundle_.reset();
    heart_rate_device_bundle_.reset();
    service_ptr_ = nullptr;
    SetBrowserClientForTesting(old_browser_client_);
    BluetoothBlocklist::Get().ResetToDefaultValuesForTest();
    RenderViewHostImplTestHarness::TearDown();
  }

  mojo::PendingAssociatedRemote<WebBluetoothCharacteristicClient>
  BindCharacteristicClientAndPassRemote() {
    return characteristic_client_.BindNewEndpointClientAndPassRemote();
  }

 protected:
  blink::mojom::WebBluetoothLeScanFilterPtr CreateScanFilter(
      const std::string& name,
      const std::string& name_prefix) {
    std::optional<std::vector<device::BluetoothUUID>> services;
    services.emplace();
    services->push_back(device::BluetoothUUID(kBatteryServiceUUIDString));
    return blink::mojom::WebBluetoothLeScanFilter::New(
        services, name, name_prefix, /*manufacturer_data=*/std::nullopt);
  }

  blink::mojom::WebBluetoothResult RequestScanningStartAndSimulatePromptEvent(
      const blink::mojom::WebBluetoothLeScanFilter& filter,
      FakeWebBluetoothAdvertisementClient* client,
      BluetoothScanningPrompt::Event event) {
    contents()->GetPrimaryMainFrame()->SimulateUserActivation();
    mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
        client_remote;
    client->BindReceiver(client_remote.InitWithNewEndpointAndPassReceiver());
    auto options = blink::mojom::WebBluetoothRequestLEScanOptions::New();
    options->filters.emplace();
    auto filter_ptr = blink::mojom::WebBluetoothLeScanFilter::New(
        filter.services, filter.name, filter.name_prefix,
        /*manufacturer_data=*/std::nullopt);
    options->filters->push_back(std::move(filter_ptr));

    // Use two RunLoops to guarantee the order of operations for this test.
    // |callback_loop| guarantees that RequestScanningStartCallback has finished
    // executing and |result| has been populated. |request_loop| ensures that
    // the entire RequestScanningStart flow has finished before the method
    // returns.
    base::RunLoop callback_loop, request_loop;
    blink::mojom::WebBluetoothResult result;
    service_ptr_->RequestScanningStart(
        std::move(client_remote), std::move(options),
        base::BindLambdaForTesting(
            [&callback_loop, &result](blink::mojom::WebBluetoothResult r) {
              result = std::move(r);
              callback_loop.Quit();
            }));

    // Post a task to simulate a prompt event during a call to
    // RequestScanningStart().
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindLambdaForTesting(
                       [&callback_loop, &event, &request_loop, this]() {
                         browser_client_.bluetooth_delegate()
                             ->RunBluetoothScanningPromptEventCallback(event);
                         callback_loop.Run();
                         request_loop.Quit();
                       }));
    request_loop.Run();
    return result;
  }

  blink::WebBluetoothDeviceId RegisterTestCharacteristic() {
    const auto battery_device_id = AddTestDevice(battery_device_bundle());

    auto& device = battery_device_bundle_->device();
    device.SetGattServicesDiscoveryComplete(true);

    FakeBluetoothCharacteristic& test_characteristic =
        battery_device_bundle().characteristic();

    {
      base::RunLoop run_loop;
      service_ptr_->RemoteServerGetPrimaryServices(
          battery_device_id, WebBluetoothGATTQueryQuantity::SINGLE,
          battery_device_bundle().service().GetUUID(),
          base::BindLambdaForTesting(
              [&run_loop](
                  WebBluetoothResult result,
                  std::optional<std::vector<WebBluetoothRemoteGATTServicePtr>>
                      services) {
                EXPECT_EQ(result, WebBluetoothResult::SUCCESS);
                run_loop.Quit();
              }));
      run_loop.Run();
    }

    {
      base::RunLoop run_loop;
      service_ptr_->RemoteServiceGetCharacteristics(
          battery_device_bundle().service().GetIdentifier(),
          WebBluetoothGATTQueryQuantity::SINGLE, test_characteristic.GetUUID(),
          base::BindLambdaForTesting(
              [&run_loop](
                  WebBluetoothResult result,
                  std::optional<
                      std::vector<WebBluetoothRemoteGATTCharacteristicPtr>>
                      characteristic) {
                EXPECT_EQ(result, WebBluetoothResult::SUCCESS);
                run_loop.Quit();
              }));
      run_loop.Run();
    }

    return battery_device_id;
  }

  // Connects to the device with |device_id| and returns the result together
  // with the maxWriteWithoutResponseSize seeded in the connect response.
  std::pair<WebBluetoothResult, uint16_t> ConnectToDevice(
      const blink::WebBluetoothDeviceId& device_id) {
    TestFuture<WebBluetoothResult, uint16_t> connect_future;
    service_ptr_->RemoteServerConnect(
        device_id, server_client_.BindNewEndpointAndPassRemote(),
        connect_future.GetCallback());
    return {connect_future.Get<0>(), connect_future.Get<1>()};
  }

  FakeBluetoothDeviceBundle& battery_device_bundle() const {
    return *battery_device_bundle_;
  }

  FakeBluetoothDeviceBundle& heart_rate_device_bundle() const {
    return *heart_rate_device_bundle_;
  }

  blink::WebBluetoothDeviceId AddTestDevice(
      FakeBluetoothDeviceBundle& device_bundle) {
    auto device_options = blink::mojom::WebBluetoothRequestDeviceOptions::New();
    device_options->accept_all_devices = true;
    device_options->optional_services.push_back(
        device_bundle.service().GetUUID());
    blink::WebBluetoothDeviceId id = service_ptr_->allowed_devices().AddDevice(
        device_bundle.device().GetAddress(), device_options);
    browser_client_.bluetooth_delegate()->AddDevice(
        device_bundle.device().GetAddress(), id);
    return id;
  }

  void DeleteService() {
    // This is a hack; destruction is normally implicitly triggered by
    // navigation or destruction of the frame itself, and not explicitly like
    // this test does.
    WebBluetoothServiceImpl::DeleteForCurrentDocument(
        &service_ptr_.ExtractAsDangling()->render_frame_host());
  }

  void RequestDevice(
      blink::mojom::WebBluetoothRequestDeviceOptionsPtr options,
      blink::mojom::WebBluetoothService::RequestDeviceCallback callback) {
    service_ptr_->RequestDevice(std::move(options), std::move(callback));
  }

  void ForgetDevice(
      const blink::WebBluetoothDeviceId& device_id,
      blink::mojom::WebBluetoothService::ForgetDeviceCallback callback) {
    service_ptr_->ForgetDevice(device_id, std::move(callback));
  }

  void RemoteServerConnect(
      const blink::WebBluetoothDeviceId& device_id,
      mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothServerClient>
          client,
      blink::mojom::WebBluetoothService::RemoteServerConnectCallback callback) {
    service_ptr_->RemoteServerConnect(device_id, std::move(client),
                                      std::move(callback));
  }

  void RemoteCharacteristicStartNotifications(
      const std::string& characteristic_instance_id,
      mojo::PendingAssociatedRemote<
          blink::mojom::WebBluetoothCharacteristicClient> client,
      blink::mojom::WebBluetoothService::
          RemoteCharacteristicStartNotificationsCallback callback) {
    service_ptr_->RemoteCharacteristicStartNotifications(
        characteristic_instance_id, std::move(client), std::move(callback));
  }

  void RemoteCharacteristicStopNotifications(
      const std::string& characteristic_instance_id,
      blink::mojom::WebBluetoothService::
          RemoteCharacteristicStopNotificationsCallback callback) {
    service_ptr_->RemoteCharacteristicStopNotifications(
        characteristic_instance_id, std::move(callback));
  }

  void RemoteCharacteristicStartNotificationsInternal(
      const std::string& characteristic_instance_id,
      mojo::AssociatedRemote<blink::mojom::WebBluetoothCharacteristicClient>
          client,
      blink::mojom::WebBluetoothService::
          RemoteCharacteristicStartNotificationsCallback callback) {
    service_ptr_->RemoteCharacteristicStartNotificationsInternal(
        characteristic_instance_id, std::move(client), std::move(callback));
  }

  void GattCharacteristicValueChanged(
      device::BluetoothAdapter* adapter,
      device::BluetoothRemoteGattCharacteristic* characteristic,
      const std::vector<uint8_t>& value) {
    service_ptr_->GattCharacteristicValueChanged(adapter, characteristic,
                                                 value);
  }

  bool HasNotifySession(const std::string& characteristic_instance_id) {
    return service_ptr_->characteristic_id_to_notify_session_.contains(
        characteristic_instance_id);
  }

  std::string GetAllowedDeviceAddress(
      const blink::WebBluetoothDeviceId& device_id) {
    return service_ptr_->allowed_devices().GetDeviceAddress(device_id);
  }

  // Flushes the posted notification task along with the Mojo delivery task that
  // it posts in turn.
  void FlushNotificationDelivery() {
    base::test::TestFuture<void> flush_future;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](base::OnceClosure closure) {
              base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                  FROM_HERE, std::move(closure));
            },
            flush_future.GetCallback()));
    EXPECT_TRUE(flush_future.Wait());
  }

  bool HasDeviceChooserController() {
    return !!service_ptr_->device_chooser_controller_;
  }

  bool HasScanningDiscoverySession() {
    return !!service_ptr_->ble_scan_discovery_session_;
  }

  bool HasScanningPromptController() {
    return !!service_ptr_->device_scanning_prompt_controller_;
  }

  // Makes the delegate return a prompt whose destruction deletes the
  // WebContents, and therefore the service.
  void UseWebContentsDestroyingScanningPrompt() {
    browser_client_.bluetooth_delegate()
        ->set_show_bluetooth_scanning_prompt_callback(
            base::BindRepeating(&WebBluetoothServiceImplTest::
                                    CreateWebContentsDestroyingScanningPrompt,
                                base::Unretained(this)));
  }

  std::unique_ptr<BluetoothScanningPrompt>
  CreateWebContentsDestroyingScanningPrompt(
      RenderFrameHost* frame,
      const BluetoothScanningPrompt::EventHandler& event_handler) {
    scanning_prompt_shown_.SetValue();
    return std::make_unique<WebContentsDestroyingScanningPrompt>(
        base::BindOnce(&WebBluetoothServiceImplTest::DestroyContentsFromPrompt,
                       base::Unretained(this)));
  }

  void DestroyContentsFromPrompt() {
    service_ptr_ = nullptr;
    DeleteContents();
    contents_destroyed_.SetValue();
  }

  void RequestScanningStart(
      FakeWebBluetoothAdvertisementClient& client,
      blink::mojom::WebBluetoothLeScanFilterPtr filter,
      WebBluetoothService::RequestScanningStartCallback callback) {
    contents()->GetPrimaryMainFrame()->SimulateUserActivation();
    mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
        client_remote;
    client.BindReceiver(client_remote.InitWithNewEndpointAndPassReceiver());
    auto options = blink::mojom::WebBluetoothRequestLEScanOptions::New();
    options->filters.emplace();
    options->filters->push_back(std::move(filter));
    service_ptr_->RequestScanningStart(std::move(client_remote),
                                       std::move(options), std::move(callback));
  }

  void WatchAdvertisementsForDevice(
      const blink::WebBluetoothDeviceId& device_id,
      mojo::PendingAssociatedRemote<
          blink::mojom::WebBluetoothAdvertisementClient> client_remote,
      WebBluetoothService::WatchAdvertisementsForDeviceCallback callback) {
    service_ptr_->WatchAdvertisementsForDevice(
        device_id, std::move(client_remote), std::move(callback));
  }

  void SetChooserOnDestroyCallback(base::RepeatingClosure on_destroy) {
    browser_client_.bluetooth_delegate()->set_run_bluetooth_chooser_callback(
        base::BindRepeating(
            [](base::RepeatingClosure on_destroy, RenderFrameHost* frame,
               const BluetoothChooser::EventHandler& event_handler)
                -> std::unique_ptr<BluetoothChooser> {
              return std::make_unique<WebContentsDestroyingChooser>(
                  std::move(on_destroy));
            },
            std::move(on_destroy)));
  }

  void SetScanningPromptOnDestroyCallback(base::RepeatingClosure on_destroy) {
    browser_client_.bluetooth_delegate()
        ->set_show_bluetooth_scanning_prompt_callback(base::BindRepeating(
            [](TestFuture<void>* prompt_shown,
               base::RepeatingClosure on_destroy, RenderFrameHost* frame,
               const BluetoothScanningPrompt::EventHandler& event_handler)
                -> std::unique_ptr<BluetoothScanningPrompt> {
              prompt_shown->SetValue();
              return std::make_unique<WebContentsDestroyingScanningPrompt>(
                  std::move(on_destroy));
            },
            &scanning_prompt_shown_, std::move(on_destroy)));
  }

  scoped_refptr<FakeBluetoothAdapter> adapter_;
  raw_ptr<WebBluetoothServiceImpl> service_ptr_ = nullptr;
  mojo::Remote<blink::mojom::WebBluetoothService> service_;
  TestContentBrowserClient browser_client_;
  raw_ptr<ContentBrowserClient> old_browser_client_ = nullptr;
  std::unique_ptr<FakeBluetoothDeviceBundle> battery_device_bundle_;
  std::unique_ptr<FakeBluetoothDeviceBundle> heart_rate_device_bundle_;
  FakeWebBluetoothCharacteristicClient characteristic_client_;
  FakeWebBluetoothServerClient server_client_;
  TestFuture<void> scanning_prompt_shown_;
  TestFuture<void> contents_destroyed_;
};

TEST_F(WebBluetoothServiceImplTest, DestroyedDuringRequestDevice) {
  contents()->GetPrimaryMainFrame()->SimulateUserActivation();
  auto options = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options->accept_all_devices = true;

  base::MockCallback<WebBluetoothServiceImpl::RequestDeviceCallback> callback;
  EXPECT_CALL(callback, Run).Times(0);
  service_ptr_->RequestDevice(std::move(options), callback.Get());

  base::RunLoop loop;
  DeleteService();
  loop.RunUntilIdle();
}

TEST_F(WebBluetoothServiceImplTest, DestroyedDuringRequestDeviceReset) {
  contents()->GetPrimaryMainFrame()->SimulateUserActivation();
  browser_client_.bluetooth_delegate()->set_run_bluetooth_chooser_callback(
      base::BindLambdaForTesting(
          [this](RenderFrameHost* frame,
                 const BluetoothChooser::EventHandler& event_handler)
              -> std::unique_ptr<BluetoothChooser> {
            return std::make_unique<WebContentsDestroyingChooser>(
                base::BindLambdaForTesting([this]() {
                  service_ptr_ = nullptr;
                  DeleteContents();
                }));
          }));

  // Initial RequestDevice call opens the chooser.
  auto options1 = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options1->accept_all_devices = true;
  TestFuture<WebBluetoothResult, blink::mojom::WebBluetoothDevicePtr> future1;
  service_ptr_->RequestDevice(std::move(options1), future1.GetCallback());

  // A duplicate or subsequent RequestDevice call while the chooser is open
  // triggers device_chooser_controller_.reset(). In topologies where widget
  // closure destroys the hosting WebContents, WebBluetoothServiceImpl is
  // destroyed. Ensure this returns cleanly without UAF.
  auto options2 = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options2->accept_all_devices = true;
  TestFuture<WebBluetoothResult, blink::mojom::WebBluetoothDevicePtr> future2;
  service_ptr_->RequestDevice(std::move(options2), future2.GetCallback());

  // The first request was cancelled during chooser closure.
  ASSERT_TRUE(future1.IsReady());
  EXPECT_EQ(future1.Get<0>(), WebBluetoothResult::CHOOSER_CANCELLED);
  EXPECT_FALSE(future1.Get<1>());

  // The second request bailed out due to synchronous destruction; its
  // callback was dropped without running.
  EXPECT_FALSE(future2.IsReady());
}

TEST_F(WebBluetoothServiceImplTest, StaleOnGetDeviceDoesNotResetActiveChooser) {
  contents()->GetPrimaryMainFrame()->SimulateUserActivation();

  bool destroy_on_close = true;
  bool chooser_destroyed = false;
  BluetoothChooser::EventHandler chooser_event_handler;
  // Ensure the chooser is torn down before stack locals unwind if any ASSERT
  // fails early.
  base::ScopedClosureRunner cleanup_chooser(base::BindLambdaForTesting([&]() {
    destroy_on_close = false;
    if (service_ptr_) {
      DeleteService();
    }
  }));
  browser_client_.bluetooth_delegate()->set_run_bluetooth_chooser_callback(
      base::BindLambdaForTesting(
          [this, &destroy_on_close, &chooser_destroyed, &chooser_event_handler](
              RenderFrameHost* frame,
              const BluetoothChooser::EventHandler& event_handler)
              -> std::unique_ptr<BluetoothChooser> {
            chooser_event_handler = event_handler;
            return std::make_unique<WebContentsDestroyingChooser>(
                base::BindLambdaForTesting(
                    [this, &destroy_on_close, &chooser_destroyed]() {
                      chooser_destroyed = true;
                      if (destroy_on_close) {
                        DestroyContentsFromPrompt();
                      }
                    }));
          }));

  // First request fails validation against the blocklist and posts an
  // asynchronous error callback to OnGetDevice().
  auto blocked_filter = blink::mojom::WebBluetoothLeScanFilter::New();
  blocked_filter->services.emplace();
  blocked_filter->services->emplace_back("1812");
  auto options1 = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options1->filters.emplace();
  options1->filters->push_back(std::move(blocked_filter));
  TestFuture<WebBluetoothResult, blink::mojom::WebBluetoothDevicePtr> future1;
  RequestDevice(std::move(options1), future1.GetCallback());

  // Second request replaces the first controller and opens a live chooser
  // before the first request's posted OnGetDevice() runs.
  auto options2 = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options2->accept_all_devices = true;
  TestFuture<WebBluetoothResult, blink::mojom::WebBluetoothDevicePtr> future2;
  RequestDevice(std::move(options2), future2.GetCallback());
  ASSERT_TRUE(chooser_event_handler);
  ASSERT_TRUE(HasDeviceChooserController());

  // Running the stale posted callback from the first request must report its
  // error without resetting the second request's active chooser.
  ASSERT_TRUE(future1.Wait());
  EXPECT_EQ(future1.Get<0>(),
            WebBluetoothResult::
                REQUEST_DEVICE_WITH_BLOCKLISTED_UUID_OR_MANUFACTURER_DATA);
  EXPECT_FALSE(future1.Get<1>());
  EXPECT_FALSE(chooser_destroyed);
  EXPECT_FALSE(contents_destroyed_.IsReady());
  ASSERT_TRUE(service_ptr_);
  EXPECT_TRUE(HasDeviceChooserController());
  EXPECT_FALSE(future2.IsReady());

  // Completing the second request normally still succeeds and closes the
  // chooser cleanly.
  destroy_on_close = false;
  chooser_event_handler.Run(BluetoothChooserEvent::SELECTED,
                            battery_device_bundle().device().GetAddress());
  ASSERT_TRUE(future2.Wait());
  EXPECT_EQ(future2.Get<0>(), WebBluetoothResult::SUCCESS);
  ASSERT_TRUE(future2.Get<1>());
  EXPECT_EQ(future2.Get<1>()->name, battery_device_bundle().device().GetName());
  EXPECT_TRUE(chooser_destroyed);
  EXPECT_FALSE(HasDeviceChooserController());
}

TEST_F(WebBluetoothServiceImplTest, DestroyedDuringOnGetDeviceReset) {
  contents()->GetPrimaryMainFrame()->SimulateUserActivation();
  EXPECT_CALL(*adapter_, IsPowered()).WillRepeatedly(Return(true));
  TestFuture<void> start_scan_complete;
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);
  adapter_->SetOnStartScanCompleteCallback(start_scan_complete.GetCallback());

  BluetoothChooser::EventHandler chooser_event_handler;
  browser_client_.bluetooth_delegate()->set_run_bluetooth_chooser_callback(
      base::BindLambdaForTesting(
          [&chooser_event_handler](
              RenderFrameHost* frame,
              const BluetoothChooser::EventHandler& event_handler)
              -> std::unique_ptr<BluetoothChooser> {
            chooser_event_handler = event_handler;
            return std::make_unique<BluetoothChooser>();
          }));

  auto options = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options->accept_all_devices = true;
  TestFuture<WebBluetoothResult, blink::mojom::WebBluetoothDevicePtr> future;
  RequestDevice(std::move(options), future.GetCallback());
  ASSERT_TRUE(chooser_event_handler);

  // Wait until FakeBluetoothAdapter delivers the active discovery session to
  // the chooser controller.
  ASSERT_TRUE(start_scan_complete.Wait());

  // Stopping discovery during device_chooser_controller_.reset() inside
  // OnGetDevice() synchronously destroys the hosting WebContents and `this`.
  EXPECT_CALL(*adapter_, StopScan)
      .WillOnce([this](device::BluetoothAdapter::DiscoverySessionResultCallback
                           callback) {
        ASSERT_TRUE(service_ptr_);
        EXPECT_FALSE(HasDeviceChooserController());
        DestroyContentsFromPrompt();
      });

  chooser_event_handler.Run(BluetoothChooserEvent::CANCELLED, std::string());
  ASSERT_TRUE(contents_destroyed_.Wait());
  EXPECT_FALSE(future.IsReady());
}

TEST_F(WebBluetoothServiceImplTest,
       ChooserCloseHidesContentsDuringDestruction) {
  contents()->GetPrimaryMainFrame()->SimulateUserActivation();
  bool chooser_destroyed = false;
  SetChooserOnDestroyCallback(base::BindLambdaForTesting([&]() {
    chooser_destroyed = true;
    contents()->SetVisibilityAndNotifyObservers(Visibility::HIDDEN);
  }));

  // Open the device chooser so `device_chooser_controller_` owns a live UI.
  auto options = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options->accept_all_devices = true;
  TestFuture<WebBluetoothResult, blink::mojom::WebBluetoothDevicePtr>
      device_future;
  RequestDevice(std::move(options), device_future.GetCallback());

  // Queue a pending watchAdvertisements request so
  // `watch_advertisements_pending_clients_` is non-empty when the service is
  // destroyed.
  const auto battery_device_id = AddTestDevice(battery_device_bundle());
  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote;
  battery_device_bundle().advertisement_client().BindReceiver(
      client_remote.InitWithNewEndpointAndPassReceiver());
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);
  TestFuture<WebBluetoothResult> watch_future;
  WatchAdvertisementsForDevice(battery_device_id, std::move(client_remote),
                               watch_future.GetCallback());

  // Destroying the service closes the chooser, which hides the WebContents.
  // Because the service stops observing WebContents before destroying its
  // members, OnVisibilityChanged() must not re-enter
  // ClearAdvertisementClients() on already-destroyed members.
  DeleteService();

  EXPECT_TRUE(chooser_destroyed);
  EXPECT_FALSE(device_future.IsReady());
  EXPECT_EQ(watch_future.Get(),
            WebBluetoothResult::WATCH_ADVERTISEMENTS_ABORTED);
}

TEST_F(WebBluetoothServiceImplTest, ChooserCloseLosesFocusDuringDestruction) {
  contents()->GetPrimaryMainFrame()->SimulateUserActivation();
  bool chooser_destroyed = false;
  SetChooserOnDestroyCallback(base::BindLambdaForTesting([&]() {
    chooser_destroyed = true;
    main_test_rfh()->GetRenderWidgetHost()->LostFocus();
  }));

  auto options = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options->accept_all_devices = true;
  TestFuture<WebBluetoothResult, blink::mojom::WebBluetoothDevicePtr>
      device_future;
  RequestDevice(std::move(options), device_future.GetCallback());

  const auto battery_device_id = AddTestDevice(battery_device_bundle());
  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote;
  battery_device_bundle().advertisement_client().BindReceiver(
      client_remote.InitWithNewEndpointAndPassReceiver());
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);
  TestFuture<WebBluetoothResult> watch_future;
  WatchAdvertisementsForDevice(battery_device_id, std::move(client_remote),
                               watch_future.GetCallback());

  DeleteService();

  EXPECT_TRUE(chooser_destroyed);
  EXPECT_FALSE(device_future.IsReady());
  EXPECT_EQ(watch_future.Get(),
            WebBluetoothResult::WATCH_ADVERTISEMENTS_ABORTED);
}

TEST_F(WebBluetoothServiceImplTest,
       ScanningPromptCloseRevokesPermissionDuringDestruction) {
  const auto battery_device_id = AddTestDevice(battery_device_bundle());
  auto [connect_result, max_write_size] = ConnectToDevice(battery_device_id);
  EXPECT_EQ(connect_result, WebBluetoothResult::SUCCESS);

  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);
  bool prompt_destroyed = false;
  SetScanningPromptOnDestroyCallback(base::BindLambdaForTesting([&]() {
    prompt_destroyed = true;
    browser_client_.bluetooth_delegate()->set_has_device_permission(false);
    browser_client_.bluetooth_delegate()->RevokePermission(
        contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  }));
  // Destroying the service stops the active scanning discovery session.
  EXPECT_CALL(*adapter_, StopScan).Times(1);

  FakeWebBluetoothAdvertisementClient scan_client;
  TestFuture<WebBluetoothResult> scan_future;
  RequestScanningStart(scan_client, CreateScanFilter("a", "b"),
                       scan_future.GetCallback());
  EXPECT_TRUE(scanning_prompt_shown_.Wait());

  // Destroying the service closes the scanning prompt, which triggers
  // RevokePermission(). Because `observer_` is reset before controller
  // teardown, OnPermissionRevoked() must not re-enter and send
  // GATTServerDisconnected(). Waiting for the Mojo pipe to close guarantees any
  // queued GATTServerDisconnected() message would have been delivered first.
  TestFuture<void> pipe_closed;
  server_client_.SetPipeDisconnectCallback(pipe_closed.GetCallback());
  DeleteService();
  EXPECT_TRUE(pipe_closed.Wait());

  EXPECT_TRUE(prompt_destroyed);
  EXPECT_EQ(scan_future.Get(), WebBluetoothResult::PROMPT_CANCELED);
  EXPECT_FALSE(server_client_.disconnected());
}

TEST_F(WebBluetoothServiceImplTest,
       ScanningPromptCloseHidesContentsDuringDestruction) {
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);
  testing::InSequence seq;
  testing::MockFunction<void()> prompt_hidden_done;
  // OnVisibilityChanged() must not re-enter ClearAdvertisementClients() while
  // the scanning prompt is closing; discovery should only stop afterward during
  // member destruction.
  EXPECT_CALL(prompt_hidden_done, Call());
  EXPECT_CALL(*adapter_, StopScan).Times(1);

  bool prompt_destroyed = false;
  SetScanningPromptOnDestroyCallback(base::BindLambdaForTesting([&]() {
    prompt_destroyed = true;
    contents()->SetVisibilityAndNotifyObservers(Visibility::HIDDEN);
    prompt_hidden_done.Call();
  }));

  FakeWebBluetoothAdvertisementClient scan_client;
  TestFuture<WebBluetoothResult> scan_future;
  RequestScanningStart(scan_client, CreateScanFilter("a", "b"),
                       scan_future.GetCallback());
  EXPECT_TRUE(scanning_prompt_shown_.Wait());

  const auto battery_device_id = AddTestDevice(battery_device_bundle());
  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      watch_client_remote;
  battery_device_bundle().advertisement_client().BindReceiver(
      watch_client_remote.InitWithNewEndpointAndPassReceiver());
  TestFuture<WebBluetoothResult> watch_future;
  WatchAdvertisementsForDevice(battery_device_id,
                               std::move(watch_client_remote),
                               watch_future.GetCallback());
  EXPECT_EQ(watch_future.Get(), WebBluetoothResult::SUCCESS);

  DeleteService();

  EXPECT_TRUE(prompt_destroyed);
  EXPECT_EQ(scan_future.Get(), WebBluetoothResult::PROMPT_CANCELED);
}

TEST_F(WebBluetoothServiceImplTest, DestroyedDuringRunBluetoothChooserBailOut) {
  contents()->GetPrimaryMainFrame()->SimulateUserActivation();
  browser_client_.bluetooth_delegate()->set_run_bluetooth_chooser_callback(
      base::BindLambdaForTesting(
          [this](RenderFrameHost* frame,
                 const BluetoothChooser::EventHandler& event_handler)
              -> std::unique_ptr<BluetoothChooser> {
            DeleteService();
            event_handler.Run(BluetoothChooserEvent::CANCELLED, std::string());
            return nullptr;
          }));

  auto options = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options->accept_all_devices = true;
  base::MockCallback<WebBluetoothServiceImpl::RequestDeviceCallback> callback;
  EXPECT_CALL(callback, Run).Times(0);
  RequestDevice(std::move(options), callback.Get());

  task_environment()->RunUntilIdle();
}

TEST_F(WebBluetoothServiceImplTest,
       CancelledSynchronouslyDuringRunBluetoothChooser) {
  contents()->GetPrimaryMainFrame()->SimulateUserActivation();
  EXPECT_CALL(*adapter_, IsPowered()).Times(0);
  browser_client_.bluetooth_delegate()->set_run_bluetooth_chooser_callback(
      base::BindLambdaForTesting(
          [](RenderFrameHost* frame,
             const BluetoothChooser::EventHandler& event_handler) {
            event_handler.Run(BluetoothChooserEvent::CANCELLED, std::string());
            return std::make_unique<BluetoothChooser>();
          }));

  auto options = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options->accept_all_devices = true;
  TestFuture<WebBluetoothResult, blink::mojom::WebBluetoothDevicePtr> future;
  RequestDevice(std::move(options), future.GetCallback());

  EXPECT_EQ(future.Get<0>(), WebBluetoothResult::CHOOSER_CANCELLED);
  EXPECT_FALSE(future.Get<1>());
}

TEST_F(WebBluetoothServiceImplTest,
       CannotAskForScanningPermissionWhenOsPermissionDenied) {
  class CannotAskBluetoothChooser : public BluetoothChooser {
   public:
    bool CanAskForScanningPermission() override { return false; }
  };

  contents()->GetPrimaryMainFrame()->SimulateUserActivation();
  ON_CALL(*adapter_, GetOsPermissionStatus())
      .WillByDefault(
          testing::Return(device::BluetoothAdapter::PermissionStatus::kDenied));
  browser_client_.bluetooth_delegate()->set_run_bluetooth_chooser_callback(
      base::BindLambdaForTesting(
          [](RenderFrameHost* frame,
             const BluetoothChooser::EventHandler& event_handler)
              -> std::unique_ptr<BluetoothChooser> {
            return std::make_unique<CannotAskBluetoothChooser>();
          }));

  auto options = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options->accept_all_devices = true;
  TestFuture<WebBluetoothResult, blink::mojom::WebBluetoothDevicePtr> future;
  RequestDevice(std::move(options), future.GetCallback());

  EXPECT_EQ(
      future.Get<0>(),
      WebBluetoothResult::CHOOSER_NOT_SHOWN_USER_DENIED_PERMISSION_TO_SCAN);
  EXPECT_FALSE(future.Get<1>());
}

TEST_F(WebBluetoothServiceImplTest, DuplicateTerminalChooserEventIgnored) {
  contents()->GetPrimaryMainFrame()->SimulateUserActivation();
  BluetoothChooser::EventHandler chooser_event_handler;
  browser_client_.bluetooth_delegate()->set_run_bluetooth_chooser_callback(
      base::BindLambdaForTesting(
          [&chooser_event_handler](
              RenderFrameHost* frame,
              const BluetoothChooser::EventHandler& event_handler) {
            chooser_event_handler = event_handler;
            return std::make_unique<BluetoothChooser>();
          }));

  auto options = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options->accept_all_devices = true;
  TestFuture<WebBluetoothResult, blink::mojom::WebBluetoothDevicePtr> future;
  RequestDevice(std::move(options), future.GetCallback());
  ASSERT_TRUE(chooser_event_handler);

  // Sending a RESCAN event while the chooser is open keeps it alive, and a
  // second terminal event after SELECTED must be a safe no-op rather than
  // crashing on a consumed callback.
  chooser_event_handler.Run(BluetoothChooserEvent::RESCAN, std::string());
  chooser_event_handler.Run(BluetoothChooserEvent::SELECTED,
                            battery_device_bundle().device().GetAddress());
  chooser_event_handler.Run(BluetoothChooserEvent::CANCELLED, std::string());

  EXPECT_EQ(future.Get<0>(), WebBluetoothResult::SUCCESS);
  ASSERT_TRUE(future.Get<1>());
  EXPECT_EQ(future.Get<1>()->name, battery_device_bundle().device().GetName());
}

TEST_F(WebBluetoothServiceImplTest, RequestDeviceWithoutUserActivation) {
  auto options = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options->accept_all_devices = true;

  TestFuture<blink::mojom::WebBluetoothResult,
             blink::mojom::WebBluetoothDevicePtr>
      future;
  service_ptr_->RequestDevice(std::move(options), future.GetCallback());
  EXPECT_EQ(future.Get<0>(),
            blink::mojom::WebBluetoothResult::USER_ACTIVATION_REQUIRED);
  EXPECT_TRUE(future.Get<1>().is_null());
}

TEST_F(WebBluetoothServiceImplTest, RequestDeviceDoesNotConsumeUserActivation) {
  contents()->GetPrimaryMainFrame()->SimulateUserActivation();

  auto options1 = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options1->accept_all_devices = true;
  TestFuture<blink::mojom::WebBluetoothResult,
             blink::mojom::WebBluetoothDevicePtr>
      future1;
  service_ptr_->RequestDevice(std::move(options1), future1.GetCallback());
  EXPECT_NE(future1.Get<0>(),
            blink::mojom::WebBluetoothResult::USER_ACTIVATION_REQUIRED);

  auto options2 = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options2->accept_all_devices = true;
  TestFuture<blink::mojom::WebBluetoothResult,
             blink::mojom::WebBluetoothDevicePtr>
      future2;
  service_ptr_->RequestDevice(std::move(options2), future2.GetCallback());
  EXPECT_NE(future2.Get<0>(),
            blink::mojom::WebBluetoothResult::USER_ACTIVATION_REQUIRED);
}

TEST_F(WebBluetoothServiceImplTest, RequestDeviceWhenDocumentNotActive) {
  contents()->GetPrimaryMainFrame()->SimulateUserActivation();
  static_cast<RenderFrameHostImpl*>(contents()->GetPrimaryMainFrame())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(contents()->GetPrimaryMainFrame()->IsActive());

  auto options = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options->accept_all_devices = true;

  TestFuture<blink::mojom::WebBluetoothResult,
             blink::mojom::WebBluetoothDevicePtr>
      future;
  service_ptr_->RequestDevice(std::move(options), future.GetCallback());
  EXPECT_EQ(future.Get<0>(),
            blink::mojom::WebBluetoothResult::DOCUMENT_NOT_ACTIVE);
  EXPECT_TRUE(future.Get<1>().is_null());
}

TEST_F(WebBluetoothServiceImplTest,
       RemoteCharacteristicWriteValueWhenDocumentNotActive) {
  RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();
  EXPECT_CALL(test_characteristic, WriteRemoteCharacteristic_(_, _, _, _))
      .Times(0);

  static_cast<RenderFrameHostImpl*>(contents()->GetPrimaryMainFrame())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(contents()->GetPrimaryMainFrame()->IsActive());

  std::vector<uint8_t> value = {1, 2, 3};
  TestFuture<blink::mojom::WebBluetoothResult> future;
  service_->RemoteCharacteristicWriteValue(
      test_characteristic.GetIdentifier(), value,
      blink::mojom::WebBluetoothWriteType::kWriteWithoutResponse,
      future.GetCallback());
  EXPECT_EQ(future.Get(),
            blink::mojom::WebBluetoothResult::DOCUMENT_NOT_ACTIVE);
}

TEST_F(WebBluetoothServiceImplTest,
       GattAndDeviceOperationsRejectedWhenDocumentNotActive) {
  const auto device_id = RegisterTestCharacteristic();
  const std::string service_id =
      battery_device_bundle().service().GetIdentifier();
  const std::string characteristic_id =
      battery_device_bundle().characteristic().GetIdentifier();

  static_cast<RenderFrameHostImpl*>(contents()->GetPrimaryMainFrame())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(contents()->GetPrimaryMainFrame()->IsActive());

  {
    TestFuture<std::vector<blink::mojom::WebBluetoothDevicePtr>> future;
    service_->GetDevices(future.GetCallback());
    EXPECT_TRUE(future.Get().empty());
  }

  {
    mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothServerClient>
        server_client;
    std::ignore = server_client.InitWithNewEndpointAndPassReceiver();
    TestFuture<WebBluetoothResult, uint16_t> future;
    service_->RemoteServerConnect(device_id, std::move(server_client),
                                  future.GetCallback());
    EXPECT_EQ(future.Get<0>(), WebBluetoothResult::DOCUMENT_NOT_ACTIVE);
  }

  {
    TestFuture<WebBluetoothResult,
               std::optional<
                   std::vector<blink::mojom::WebBluetoothRemoteGATTServicePtr>>>
        future;
    service_->RemoteServerGetPrimaryServices(
        device_id, blink::mojom::WebBluetoothGATTQueryQuantity::MULTIPLE,
        std::nullopt, future.GetCallback());
    EXPECT_EQ(future.Get<0>(), WebBluetoothResult::DOCUMENT_NOT_ACTIVE);
    EXPECT_FALSE(future.Get<1>().has_value());
  }

  {
    TestFuture<WebBluetoothResult,
               std::optional<std::vector<
                   blink::mojom::WebBluetoothRemoteGATTCharacteristicPtr>>>
        future;
    service_->RemoteServiceGetCharacteristics(
        service_id, blink::mojom::WebBluetoothGATTQueryQuantity::MULTIPLE,
        std::nullopt, future.GetCallback());
    EXPECT_EQ(future.Get<0>(), WebBluetoothResult::DOCUMENT_NOT_ACTIVE);
    EXPECT_FALSE(future.Get<1>().has_value());
  }

  {
    TestFuture<WebBluetoothResult,
               std::optional<std::vector<
                   blink::mojom::WebBluetoothRemoteGATTDescriptorPtr>>>
        future;
    service_->RemoteCharacteristicGetDescriptors(
        characteristic_id,
        blink::mojom::WebBluetoothGATTQueryQuantity::MULTIPLE, std::nullopt,
        future.GetCallback());
    EXPECT_EQ(future.Get<0>(), WebBluetoothResult::DOCUMENT_NOT_ACTIVE);
    EXPECT_FALSE(future.Get<1>().has_value());
  }

  {
    TestFuture<WebBluetoothResult> future;
    service_->RemoteCharacteristicReadValue(
        characteristic_id,
        base::BindLambdaForTesting(
            [&future](WebBluetoothResult result, base::span<const uint8_t>) {
              future.SetValue(result);
            }));
    EXPECT_EQ(future.Get(), WebBluetoothResult::DOCUMENT_NOT_ACTIVE);
  }

  {
    mojo::PendingAssociatedRemote<
        blink::mojom::WebBluetoothCharacteristicClient>
        characteristic_client;
    std::ignore = characteristic_client.InitWithNewEndpointAndPassReceiver();
    TestFuture<WebBluetoothResult> future;
    service_->RemoteCharacteristicStartNotifications(
        characteristic_id, std::move(characteristic_client),
        future.GetCallback());
    EXPECT_EQ(future.Get(), WebBluetoothResult::DOCUMENT_NOT_ACTIVE);
  }

  {
    TestFuture<WebBluetoothResult> future;
    service_->RemoteDescriptorReadValue(
        "descriptor_id",
        base::BindLambdaForTesting(
            [&future](WebBluetoothResult result, base::span<const uint8_t>) {
              future.SetValue(result);
            }));
    EXPECT_EQ(future.Get(), WebBluetoothResult::DOCUMENT_NOT_ACTIVE);
  }

  {
    TestFuture<WebBluetoothResult> future;
    service_->RemoteDescriptorWriteValue("descriptor_id", {1, 2, 3},
                                         future.GetCallback());
    EXPECT_EQ(future.Get(), WebBluetoothResult::DOCUMENT_NOT_ACTIVE);
  }

  {
    mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
        client_remote;
    battery_device_bundle().advertisement_client().BindReceiver(
        client_remote.InitWithNewEndpointAndPassReceiver());
    TestFuture<WebBluetoothResult> future;
    service_->WatchAdvertisementsForDevice(device_id, std::move(client_remote),
                                           future.GetCallback());
    EXPECT_EQ(future.Get(), WebBluetoothResult::DOCUMENT_NOT_ACTIVE);
  }
}

TEST_F(WebBluetoothServiceImplTest, PendingDeletionTearsDownActiveSessions) {
  const auto device_id = AddTestDevice(battery_device_bundle());
  auto [connect_result, max_write_size] = ConnectToDevice(device_id);
  ASSERT_EQ(connect_result, WebBluetoothResult::SUCCESS);
  EXPECT_TRUE(contents()->IsCapabilityActive(
      WebContentsCapabilityType::kBluetoothConnected));

  RegisterTestCharacteristic();
  const std::string characteristic_id =
      battery_device_bundle().characteristic().GetIdentifier();
  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothCharacteristicClient>
      characteristic_client;
  std::ignore = characteristic_client.InitWithNewEndpointAndPassReceiver();
  TestFuture<WebBluetoothResult> notify_future;
  service_->RemoteCharacteristicStartNotifications(
      characteristic_id, std::move(characteristic_client),
      notify_future.GetCallback());
  ASSERT_EQ(notify_future.Get(), WebBluetoothResult::SUCCESS);
  EXPECT_TRUE(HasNotifySession(characteristic_id));

  TestFuture<void> disconnected_future;
  server_client_.SetDisconnectedCallback(disconnected_future.GetCallback());

  static_cast<RenderFrameHostImpl*>(contents()->GetPrimaryMainFrame())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(contents()->GetPrimaryMainFrame()->IsActive());

  EXPECT_TRUE(disconnected_future.Wait());
  EXPECT_FALSE(contents()->IsCapabilityActive(
      WebContentsCapabilityType::kBluetoothConnected));
  EXPECT_FALSE(HasNotifySession(characteristic_id));

  // Verify the Mojo receiver remains bound and late IPCs receive
  // DOCUMENT_NOT_ACTIVE.
  TestFuture<WebBluetoothResult> write_future;
  service_->RemoteCharacteristicWriteValue(
      characteristic_id, {1, 2, 3},
      blink::mojom::WebBluetoothWriteType::kWriteWithoutResponse,
      write_future.GetCallback());
  EXPECT_EQ(write_future.Get(), WebBluetoothResult::DOCUMENT_NOT_ACTIVE);
}

TEST_F(WebBluetoothServiceImplTest,
       InFlightGattConnectionDroppedWhenDocumentBecomesInactive) {
  const auto device_id = AddTestDevice(battery_device_bundle());
  device::BluetoothDevice::GattConnectionCallback captured_callback;
  EXPECT_CALL(battery_device_bundle().device(), CreateGattConnection)
      .WillOnce([&](device::BluetoothDevice::GattConnectionCallback callback,
                    std::optional<device::BluetoothUUID> uuid) {
        captured_callback = std::move(callback);
      });

  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothServerClient>
      server_client;
  std::ignore = server_client.InitWithNewEndpointAndPassReceiver();
  TestFuture<WebBluetoothResult, uint16_t> connect_future;
  service_->RemoteServerConnect(device_id, std::move(server_client),
                                connect_future.GetCallback());
  service_.FlushForTesting();
  ASSERT_TRUE(captured_callback);

  static_cast<RenderFrameHostImpl*>(contents()->GetPrimaryMainFrame())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(contents()->GetPrimaryMainFrame()->IsActive());

  auto connection =
      std::make_unique<NiceMock<device::MockBluetoothGattConnection>>(
          adapter_, battery_device_bundle().device().GetAddress());
  std::move(captured_callback)
      .Run(std::move(connection), /*error_code=*/std::nullopt);

  EXPECT_EQ(connect_future.Get<0>(), WebBluetoothResult::DOCUMENT_NOT_ACTIVE);
  EXPECT_FALSE(contents()->IsCapabilityActive(
      WebContentsCapabilityType::kBluetoothConnected));
}

TEST_F(WebBluetoothServiceImplTest,
       InFlightStartNotificationsStoppedWhenDocumentBecomesInactive) {
  RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();
  test_characteristic.DeferNextStartNotification(/*error_code=*/std::nullopt);

  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothCharacteristicClient>
      characteristic_client;
  std::ignore = characteristic_client.InitWithNewEndpointAndPassReceiver();
  TestFuture<WebBluetoothResult> start_future;
  service_->RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(), std::move(characteristic_client),
      start_future.GetCallback());
  service_.FlushForTesting();
  EXPECT_FALSE(start_future.IsReady());

  static_cast<RenderFrameHostImpl*>(contents()->GetPrimaryMainFrame())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(contents()->GetPrimaryMainFrame()->IsActive());

  EXPECT_EQ(start_future.Get(), WebBluetoothResult::DOCUMENT_NOT_ACTIVE);
  EXPECT_FALSE(HasNotifySession(test_characteristic.GetIdentifier()));

  // Completing the in-flight platform start after pending deletion must not
  // retain a notify session.
  test_characteristic.ResumeDeferredStartNotification();
  EXPECT_FALSE(HasNotifySession(test_characteristic.GetIdentifier()));
}

TEST_F(WebBluetoothServiceImplTest,
       InFlightScanningDiscoverySuccessAfterPendingDeletionDoesNotCrash) {
  contents()->GetPrimaryMainFrame()->SimulateUserActivation();
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);
  TestFuture<void> start_scan_complete;
  adapter_->SetOnStartScanCompleteCallback(start_scan_complete.GetCallback());

  FakeWebBluetoothAdvertisementClient client;
  TestFuture<WebBluetoothResult> scan_future;
  RequestScanningStart(client, CreateScanFilter("a", "b"),
                       scan_future.GetCallback());
  EXPECT_FALSE(scan_future.IsReady());

  static_cast<RenderFrameHostImpl*>(contents()->GetPrimaryMainFrame())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(contents()->GetPrimaryMainFrame()->IsActive());
  EXPECT_EQ(scan_future.Get(), WebBluetoothResult::DOCUMENT_NOT_ACTIVE);

  // Let the posted StartDiscoverySession completion callback run after
  // `request_scanning_start_callback_` was already drained on pending deletion.
  EXPECT_CALL(*adapter_, StopScan).Times(1);
  EXPECT_TRUE(start_scan_complete.Wait());
  EXPECT_FALSE(HasScanningDiscoverySession());
}

TEST_F(WebBluetoothServiceImplTest,
       InFlightScanningDiscoveryErrorAfterPendingDeletionDoesNotCrash) {
  contents()->GetPrimaryMainFrame()->SimulateUserActivation();
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::FAILED);
  TestFuture<void> start_scan_complete;
  adapter_->SetOnStartScanCompleteCallback(start_scan_complete.GetCallback());

  FakeWebBluetoothAdvertisementClient client;
  TestFuture<WebBluetoothResult> scan_future;
  RequestScanningStart(client, CreateScanFilter("a", "b"),
                       scan_future.GetCallback());
  EXPECT_FALSE(scan_future.IsReady());

  static_cast<RenderFrameHostImpl*>(contents()->GetPrimaryMainFrame())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(contents()->GetPrimaryMainFrame()->IsActive());
  EXPECT_EQ(scan_future.Get(), WebBluetoothResult::DOCUMENT_NOT_ACTIVE);

  // Let the posted StartDiscoverySession error callback run after
  // `request_scanning_start_callback_` was already drained on pending deletion.
  EXPECT_TRUE(start_scan_complete.Wait());
  EXPECT_FALSE(HasScanningDiscoverySession());
}

#if PAIR_BLUETOOTH_ON_DEMAND()
TEST_F(WebBluetoothServiceImplTest,
       InFlightWriteFailureDoesNotPairWhenDocumentNotActive) {
  RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();

  auto pairing_manager =
      std::make_unique<NiceMock<MockWebBluetoothPairingManager>>();
  EXPECT_CALL(*pairing_manager, PairForCharacteristicWriteValue).Times(0);
  service_ptr_->SetPairingManagerForTesting(std::move(pairing_manager));

  device::BluetoothGattCharacteristic::ErrorCallback captured_error_callback;
  EXPECT_CALL(test_characteristic, WriteRemoteCharacteristic_(_, _, _, _))
      .WillOnce(
          [&](base::span<const uint8_t> value,
              device::BluetoothRemoteGattCharacteristic::WriteType write_type,
              base::OnceClosure& callback,
              device::BluetoothGattCharacteristic::ErrorCallback&
                  error_callback) {
            captured_error_callback = std::move(error_callback);
          });

  TestFuture<WebBluetoothResult> write_future;
  service_->RemoteCharacteristicWriteValue(
      test_characteristic.GetIdentifier(), {1, 2, 3},
      blink::mojom::WebBluetoothWriteType::kWriteWithResponse,
      write_future.GetCallback());
  service_.FlushForTesting();
  ASSERT_TRUE(captured_error_callback);

  static_cast<RenderFrameHostImpl*>(contents()->GetPrimaryMainFrame())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(contents()->GetPrimaryMainFrame()->IsActive());

  std::move(captured_error_callback)
      .Run(device::BluetoothGattService::GattErrorCode::kNotAuthorized);
  EXPECT_EQ(write_future.Get(), WebBluetoothResult::GATT_NOT_AUTHORIZED);
}

TEST_F(WebBluetoothServiceImplTest, PendingDeletionCancelsPendingPairings) {
  auto pairing_manager =
      std::make_unique<NiceMock<MockWebBluetoothPairingManager>>();
  EXPECT_CALL(*pairing_manager, CancelPendingPairings()).Times(1);
  service_ptr_->SetPairingManagerForTesting(std::move(pairing_manager));

  static_cast<RenderFrameHostImpl*>(contents()->GetPrimaryMainFrame())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(contents()->GetPrimaryMainFrame()->IsActive());
}

TEST_F(WebBluetoothServiceImplTest,
       CancelPairingAfterForgetDeviceDoesNotReportBadMessage) {
  const auto device_id = RegisterTestCharacteristic();
  TestFuture<void> forget_future;
  service_->ForgetDevice(device_id, forget_future.GetCallback());
  EXPECT_TRUE(forget_future.Wait());
  EXPECT_TRUE(GetAllowedDeviceAddress(device_id).empty());

  // Canceling, confirming, or retrying pairing on a forgotten/revoked device
  // must not call ReceivedBadMessage() or disconnect the Mojo pipe.
  auto* pairing_delegate =
      static_cast<WebBluetoothPairingManagerDelegate*>(service_ptr_);
  pairing_delegate->CancelPairing(device_id);
  pairing_delegate->SetPinCode(device_id, "123456");
  pairing_delegate->PairConfirmed(device_id);
  TestFuture<std::optional<BluetoothDevice::ConnectErrorCode>> pair_future;
  pairing_delegate->PairDevice(device_id, /*pairing_delegate=*/nullptr,
                               pair_future.GetCallback());
  EXPECT_EQ(pair_future.Get(),
            BluetoothDevice::ConnectErrorCode::ERROR_UNKNOWN);
  service_.FlushForTesting();
  EXPECT_TRUE(service_.is_connected());
}

TEST_F(WebBluetoothServiceImplTest, ForgetDeviceCancelsInFlightOsPairing) {
  const auto device_id = RegisterTestCharacteristic();
  FakeBluetoothDevice& test_device = battery_device_bundle().device();

  BluetoothDevice::ConnectCallback captured_pair_callback;
  EXPECT_CALL(test_device, Pair)
      .WillOnce([&](BluetoothDevice::PairingDelegate*,
                    BluetoothDevice::ConnectCallback callback) {
        captured_pair_callback = std::move(callback);
      });

  TestFuture<std::optional<BluetoothDevice::ConnectErrorCode>> pair_future;
  static_cast<WebBluetoothPairingManagerDelegate*>(service_ptr_)
      ->PairDevice(device_id, /*pairing_delegate=*/nullptr,
                   pair_future.GetCallback());
  ASSERT_TRUE(captured_pair_callback);

  EXPECT_CALL(test_device, CancelPairing).Times(1);
  TestFuture<void> forget_future;
  service_->ForgetDevice(device_id, forget_future.GetCallback());
  EXPECT_TRUE(forget_future.Wait());
  EXPECT_TRUE(service_.is_connected());

  std::move(captured_pair_callback)
      .Run(BluetoothDevice::ConnectErrorCode::ERROR_AUTH_CANCELED);
  EXPECT_EQ(pair_future.Get(),
            BluetoothDevice::ConnectErrorCode::ERROR_AUTH_CANCELED);
}

TEST_F(WebBluetoothServiceImplTest,
       PairingDelegateMethodsRejectOrCancelWhenDocumentNotActive) {
  const auto device_id = RegisterTestCharacteristic();
  FakeBluetoothDevice& test_device = battery_device_bundle().device();

  static_cast<RenderFrameHostImpl*>(contents()->GetPrimaryMainFrame())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(contents()->GetPrimaryMainFrame()->IsActive());

  auto* pairing_delegate =
      static_cast<WebBluetoothPairingManagerDelegate*>(service_ptr_);

  {
    EXPECT_CALL(test_device, Pair).Times(0);
    TestFuture<std::optional<BluetoothDevice::ConnectErrorCode>> pair_future;
    pairing_delegate->PairDevice(device_id, /*pairing_delegate=*/nullptr,
                                 pair_future.GetCallback());
    EXPECT_EQ(pair_future.Get(),
              BluetoothDevice::ConnectErrorCode::ERROR_UNKNOWN);
  }

  {
    TestFuture<const BluetoothDelegate::PairPromptResult&> prompt_future;
    pairing_delegate->PromptForBluetoothPairing(
        u"Test Device", prompt_future.GetCallback(),
        BluetoothDelegate::PairingKind::kConfirmOnly, std::nullopt);
    EXPECT_EQ(prompt_future.Get().result_code,
              BluetoothDelegate::PairPromptStatus::kCancelled);
  }

  {
    EXPECT_CALL(test_device, SetPinCode).Times(0);
    EXPECT_CALL(test_device, CancelPairing).Times(1);
    pairing_delegate->SetPinCode(device_id, "123456");
  }

  {
    EXPECT_CALL(test_device, ConfirmPairing).Times(0);
    EXPECT_CALL(test_device, CancelPairing).Times(1);
    pairing_delegate->PairConfirmed(device_id);
  }
}
#endif  // PAIR_BLUETOOTH_ON_DEMAND()

TEST_F(WebBluetoothServiceImplTest,
       GetAvailabilityReturnsFalseWhenDocumentNotActive) {
  static_cast<RenderFrameHostImpl*>(contents()->GetPrimaryMainFrame())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(contents()->GetPrimaryMainFrame()->IsActive());

  TestFuture<bool> availability_future;
  service_->GetAvailability(availability_future.GetCallback());
  EXPECT_FALSE(availability_future.Get());
}

TEST_F(WebBluetoothServiceImplTest,
       ForgetDeviceWhenDocumentNotActiveDoesNotRevokePermission) {
  const auto device_id = RegisterTestCharacteristic();
  ASSERT_FALSE(GetAllowedDeviceAddress(device_id).empty());

  static_cast<RenderFrameHostImpl*>(contents()->GetPrimaryMainFrame())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(contents()->GetPrimaryMainFrame()->IsActive());

  TestFuture<void> forget_future;
  service_->ForgetDevice(device_id, forget_future.GetCallback());
  EXPECT_TRUE(forget_future.Wait());
  EXPECT_FALSE(GetAllowedDeviceAddress(device_id).empty());
}

TEST_F(WebBluetoothServiceImplTest,
       OversizedWriteBadMessagePrecedesDocumentNotActive) {
  RegisterTestCharacteristic();
  const std::string characteristic_id =
      battery_device_bundle().characteristic().GetIdentifier();

  static_cast<RenderFrameHostImpl*>(contents()->GetPrimaryMainFrame())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(contents()->GetPrimaryMainFrame()->IsActive());

  TestFuture<void> disconnect_future;
  service_.set_disconnect_handler(disconnect_future.GetCallback());

  std::vector<uint8_t> oversized_value(513, 0x01);
  base::MockCallback<
      WebBluetoothService::RemoteCharacteristicWriteValueCallback>
      callback;
  EXPECT_CALL(callback, Run).Times(0);
  service_->RemoteCharacteristicWriteValue(
      characteristic_id, oversized_value,
      blink::mojom::WebBluetoothWriteType::kWriteWithoutResponse,
      callback.Get());
  EXPECT_TRUE(disconnect_future.Wait());
}

TEST_F(WebBluetoothServiceImplTest,
       InvalidDeviceIdBadMessagePrecedesDocumentNotActive) {
  static_cast<RenderFrameHostImpl*>(contents()->GetPrimaryMainFrame())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(contents()->GetPrimaryMainFrame()->IsActive());

  TestFuture<void> disconnect_future;
  service_.set_disconnect_handler(disconnect_future.GetCallback());

  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote;
  battery_device_bundle().advertisement_client().BindReceiver(
      client_remote.InitWithNewEndpointAndPassReceiver());
  base::MockCallback<WebBluetoothService::WatchAdvertisementsForDeviceCallback>
      callback;
  EXPECT_CALL(callback, Run).Times(0);
  // Call directly on the service because Mojo StructTraits CHECK-fails when
  // serializing an invalid WebBluetoothDeviceId on the client side.
  WatchAdvertisementsForDevice(blink::WebBluetoothDeviceId(),
                               std::move(client_remote), callback.Get());
  EXPECT_TRUE(disconnect_future.Wait());
}

TEST_F(WebBluetoothServiceImplTest, PermissionAllowed) {
  blink::mojom::WebBluetoothLeScanFilterPtr filter = CreateScanFilter("a", "b");
  std::optional<WebBluetoothServiceImpl::ScanFilters> filters;
  filters.emplace();
  filters->push_back(filter.Clone());
  EXPECT_FALSE(service_ptr_->AreScanFiltersAllowed(filters));

  FakeWebBluetoothAdvertisementClient client;
  blink::mojom::WebBluetoothResult result =
      RequestScanningStartAndSimulatePromptEvent(
          *filter, &client, BluetoothScanningPrompt::Event::kAllow);
  EXPECT_EQ(result, blink::mojom::WebBluetoothResult::SUCCESS);
  // |filters| should be allowed.
  EXPECT_TRUE(service_ptr_->AreScanFiltersAllowed(filters));
}

TEST_F(WebBluetoothServiceImplTest, DestroyedDuringRequestScanningStart) {
  contents()->GetPrimaryMainFrame()->SimulateUserActivation();
  blink::mojom::WebBluetoothLeScanFilterPtr filter = CreateScanFilter("a", "b");
  std::optional<WebBluetoothServiceImpl::ScanFilters> filters;

  FakeWebBluetoothAdvertisementClient client;
  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote;
  client.BindReceiver(client_remote.InitWithNewEndpointAndPassReceiver());

  auto options = blink::mojom::WebBluetoothRequestLEScanOptions::New();
  options->filters.emplace();
  options->filters->push_back(std::move(filter));

  // The callback is currently called before delete is completed, during
  // the scanning request. Though, this is a behavior that is not mandatory
  // so not calling the callback would also be valid.
  base::RunLoop loop;
  base::MockCallback<WebBluetoothServiceImpl::RequestScanningStartCallback>
      callback;
  EXPECT_CALL(callback, Run).Times(1);
  service_ptr_->RequestScanningStart(std::move(client_remote),
                                     std::move(options), callback.Get());

  // Post a task to delete the WebBluetoothService state during a call to
  // RequestScanningStart().
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([this]() { DeleteService(); }));

  loop.RunUntilIdle();
}

TEST_F(WebBluetoothServiceImplTest, DestroyedDuringRequestScanningStartReset) {
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);
  UseWebContentsDestroyingScanningPrompt();
  // Destroying the service stops the active discovery session.
  EXPECT_CALL(*adapter_, StopScan).Times(1);

  FakeWebBluetoothAdvertisementClient client_a;
  TestFuture<WebBluetoothResult> future_a;
  RequestScanningStart(client_a, CreateScanFilter("a", "b"),
                       future_a.GetCallback());
  ASSERT_TRUE(scanning_prompt_shown_.Wait());
  ASSERT_TRUE(HasScanningDiscoverySession());

  // With a discovery session active, a second request replaces the open
  // prompt synchronously, and closing it destroys the WebContents.
  FakeWebBluetoothAdvertisementClient client_b;
  TestFuture<WebBluetoothResult> future_b;
  RequestScanningStart(client_b, CreateScanFilter("c", "d"),
                       future_b.GetCallback());

  EXPECT_TRUE(contents_destroyed_.IsReady());
  ASSERT_TRUE(future_a.IsReady());
  EXPECT_EQ(future_a.Get(), WebBluetoothResult::PROMPT_CANCELED);
  EXPECT_FALSE(future_b.IsReady());
}

TEST_F(WebBluetoothServiceImplTest,
       DestroyedDuringStartDiscoverySessionForScanningReset) {
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);
  UseWebContentsDestroyingScanningPrompt();
  // Once when A's session is dropped, once when the service is destroyed.
  EXPECT_CALL(*adapter_, StopScan)
      .Times(2)
      .WillRepeatedly(&PostStopScanSuccess);

  auto client_a = std::make_unique<FakeWebBluetoothAdvertisementClient>();
  TestFuture<WebBluetoothResult> future_a;
  RequestScanningStart(*client_a, CreateScanFilter("a", "b"),
                       future_a.GetCallback());
  ASSERT_TRUE(scanning_prompt_shown_.Wait());

  // Disconnecting A drops its client and the discovery session, but the
  // prompt stays open.
  client_a.reset();
  EXPECT_EQ(future_a.Get(), WebBluetoothResult::PROMPT_CANCELED);
  ASSERT_FALSE(HasScanningDiscoverySession());
  ASSERT_TRUE(HasScanningPromptController());

  // B restarts discovery; OnStartDiscoverySessionForScanning() replaces the
  // open prompt, and closing it destroys the WebContents.
  FakeWebBluetoothAdvertisementClient client_b;
  TestFuture<WebBluetoothResult> future_b;
  RequestScanningStart(client_b, CreateScanFilter("c", "d"),
                       future_b.GetCallback());
  ASSERT_TRUE(contents_destroyed_.Wait());
  EXPECT_FALSE(future_b.IsReady());
}

TEST_F(WebBluetoothServiceImplTest,
       DestroyedDuringDiscoverySessionErrorForScanningReset) {
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);
  UseWebContentsDestroyingScanningPrompt();
  // Only A's session is ever active.
  EXPECT_CALL(*adapter_, StopScan).WillOnce(&PostStopScanSuccess);

  auto client_a = std::make_unique<FakeWebBluetoothAdvertisementClient>();
  TestFuture<WebBluetoothResult> future_a;
  RequestScanningStart(*client_a, CreateScanFilter("a", "b"),
                       future_a.GetCallback());
  ASSERT_TRUE(scanning_prompt_shown_.Wait());

  // Disconnecting A drops its client and the discovery session, but the
  // prompt stays open.
  client_a.reset();
  EXPECT_EQ(future_a.Get(), WebBluetoothResult::PROMPT_CANCELED);
  ASSERT_FALSE(HasScanningDiscoverySession());
  ASSERT_TRUE(HasScanningPromptController());

  // B's discovery restart fails; OnDiscoverySessionErrorForScanning() resets
  // the open prompt, and closing it destroys the WebContents.
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::FAILED);
  FakeWebBluetoothAdvertisementClient client_b;
  TestFuture<WebBluetoothResult> future_b;
  RequestScanningStart(client_b, CreateScanFilter("c", "d"),
                       future_b.GetCallback());
  ASSERT_TRUE(contents_destroyed_.Wait());
  EXPECT_FALSE(future_b.IsReady());
}

TEST_F(WebBluetoothServiceImplTest, RequestScanningStartWithoutUserActivation) {
  blink::mojom::WebBluetoothLeScanFilterPtr filter = CreateScanFilter("a", "b");
  FakeWebBluetoothAdvertisementClient client;
  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote;
  client.BindReceiver(client_remote.InitWithNewEndpointAndPassReceiver());

  auto options = blink::mojom::WebBluetoothRequestLEScanOptions::New();
  options->filters.emplace();
  options->filters->push_back(std::move(filter));

  TestFuture<blink::mojom::WebBluetoothResult> future;
  service_ptr_->RequestScanningStart(std::move(client_remote),
                                     std::move(options), future.GetCallback());
  EXPECT_EQ(future.Get(),
            blink::mojom::WebBluetoothResult::USER_ACTIVATION_REQUIRED);
}

TEST_F(WebBluetoothServiceImplTest, RequestScanningStartWhenDocumentNotActive) {
  contents()->GetPrimaryMainFrame()->SimulateUserActivation();
  static_cast<RenderFrameHostImpl*>(contents()->GetPrimaryMainFrame())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(contents()->GetPrimaryMainFrame()->IsActive());

  blink::mojom::WebBluetoothLeScanFilterPtr filter = CreateScanFilter("a", "b");
  FakeWebBluetoothAdvertisementClient client;
  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote;
  client.BindReceiver(client_remote.InitWithNewEndpointAndPassReceiver());

  auto options = blink::mojom::WebBluetoothRequestLEScanOptions::New();
  options->filters.emplace();
  options->filters->push_back(std::move(filter));

  TestFuture<blink::mojom::WebBluetoothResult> future;
  service_ptr_->RequestScanningStart(std::move(client_remote),
                                     std::move(options), future.GetCallback());
  EXPECT_EQ(future.Get(),
            blink::mojom::WebBluetoothResult::DOCUMENT_NOT_ACTIVE);
}

TEST_F(WebBluetoothServiceImplTest, PermissionPromptCanceled) {
  blink::mojom::WebBluetoothLeScanFilterPtr filter = CreateScanFilter("a", "b");
  std::optional<WebBluetoothServiceImpl::ScanFilters> filters;
  filters.emplace();
  filters->push_back(filter.Clone());
  EXPECT_FALSE(service_ptr_->AreScanFiltersAllowed(filters));

  FakeWebBluetoothAdvertisementClient client;
  blink::mojom::WebBluetoothResult result =
      RequestScanningStartAndSimulatePromptEvent(
          *filter, &client, BluetoothScanningPrompt::Event::kCanceled);

  EXPECT_EQ(blink::mojom::WebBluetoothResult::PROMPT_CANCELED, result);
  // |filters| should still not be allowed.
  EXPECT_FALSE(service_ptr_->AreScanFiltersAllowed(filters));
}

TEST_F(WebBluetoothServiceImplTest,
       BluetoothScanningPermissionRevokedWhenTabHidden) {
  blink::mojom::WebBluetoothLeScanFilterPtr filter = CreateScanFilter("a", "b");
  std::optional<WebBluetoothServiceImpl::ScanFilters> filters;
  filters.emplace();
  filters->push_back(filter.Clone());
  FakeWebBluetoothAdvertisementClient client;
  blink::mojom::WebBluetoothResult result =
      RequestScanningStartAndSimulatePromptEvent(
          *filter, &client, BluetoothScanningPrompt::Event::kAllow);
  EXPECT_EQ(result, blink::mojom::WebBluetoothResult::SUCCESS);
  EXPECT_TRUE(service_ptr_->AreScanFiltersAllowed(filters));

  contents()->SetVisibilityAndNotifyObservers(Visibility::HIDDEN);

  // The previously granted Bluetooth scanning permission should be revoked.
  EXPECT_FALSE(service_ptr_->AreScanFiltersAllowed(filters));
}

TEST_F(WebBluetoothServiceImplTest, DiscoverySessionStoppedWhenTabHidden) {
  blink::mojom::WebBluetoothLeScanFilterPtr filter = CreateScanFilter("a", "b");
  FakeWebBluetoothAdvertisementClient client;
  blink::mojom::WebBluetoothResult result =
      RequestScanningStartAndSimulatePromptEvent(
          *filter, &client, BluetoothScanningPrompt::Event::kAllow);
  EXPECT_EQ(result, blink::mojom::WebBluetoothResult::SUCCESS);
  ASSERT_TRUE(HasScanningDiscoverySession());

  contents()->SetVisibilityAndNotifyObservers(Visibility::HIDDEN);

  EXPECT_FALSE(HasScanningDiscoverySession());
}

TEST_F(WebBluetoothServiceImplTest, DiscoverySessionStoppedWhenFocusIsLost) {
  blink::mojom::WebBluetoothLeScanFilterPtr filter = CreateScanFilter("a", "b");
  FakeWebBluetoothAdvertisementClient client;
  blink::mojom::WebBluetoothResult result =
      RequestScanningStartAndSimulatePromptEvent(
          *filter, &client, BluetoothScanningPrompt::Event::kAllow);
  EXPECT_EQ(result, blink::mojom::WebBluetoothResult::SUCCESS);
  ASSERT_TRUE(HasScanningDiscoverySession());

  main_test_rfh()->GetRenderWidgetHost()->LostFocus();

  EXPECT_FALSE(HasScanningDiscoverySession());
}

TEST_F(WebBluetoothServiceImplTest,
       BluetoothScanningPermissionRevokedWhenTabOccluded) {
  blink::mojom::WebBluetoothLeScanFilterPtr filter = CreateScanFilter("a", "b");
  std::optional<WebBluetoothServiceImpl::ScanFilters> filters;
  filters.emplace();
  filters->push_back(filter.Clone());
  FakeWebBluetoothAdvertisementClient client;
  RequestScanningStartAndSimulatePromptEvent(
      *filter, &client, BluetoothScanningPrompt::Event::kAllow);
  EXPECT_TRUE(service_ptr_->AreScanFiltersAllowed(filters));

  contents()->SetVisibilityAndNotifyObservers(Visibility::OCCLUDED);

  // The previously granted Bluetooth scanning permission should be revoked.
  EXPECT_FALSE(service_ptr_->AreScanFiltersAllowed(filters));
}

TEST_F(WebBluetoothServiceImplTest,
       BluetoothScanningPermissionRevokedWhenFocusIsLost) {
  blink::mojom::WebBluetoothLeScanFilterPtr filter = CreateScanFilter("a", "b");
  std::optional<WebBluetoothServiceImpl::ScanFilters> filters;
  filters.emplace();
  filters->push_back(filter.Clone());
  FakeWebBluetoothAdvertisementClient client;
  RequestScanningStartAndSimulatePromptEvent(
      *filter, &client, BluetoothScanningPrompt::Event::kAllow);
  EXPECT_TRUE(service_ptr_->AreScanFiltersAllowed(filters));

  main_test_rfh()->GetRenderWidgetHost()->LostFocus();

  // The previously granted Bluetooth scanning permission should be revoked.
  EXPECT_FALSE(service_ptr_->AreScanFiltersAllowed(filters));
}

TEST_F(WebBluetoothServiceImplTest,
       BluetoothScanningPermissionRevokedWhenBlocked) {
  blink::mojom::WebBluetoothLeScanFilterPtr filter_1 =
      CreateScanFilter("a", "b");
  std::optional<WebBluetoothServiceImpl::ScanFilters> filters_1;
  filters_1.emplace();
  filters_1->push_back(filter_1.Clone());
  FakeWebBluetoothAdvertisementClient client_1;
  blink::mojom::WebBluetoothResult result_1 =
      RequestScanningStartAndSimulatePromptEvent(
          *filter_1, &client_1, BluetoothScanningPrompt::Event::kAllow);
  EXPECT_EQ(result_1, blink::mojom::WebBluetoothResult::SUCCESS);
  EXPECT_TRUE(service_ptr_->AreScanFiltersAllowed(filters_1));
  EXPECT_FALSE(client_1.on_connection_error_called());

  blink::mojom::WebBluetoothLeScanFilterPtr filter_2 =
      CreateScanFilter("c", "d");
  std::optional<WebBluetoothServiceImpl::ScanFilters> filters_2;
  filters_2.emplace();
  filters_2->push_back(filter_2.Clone());
  FakeWebBluetoothAdvertisementClient client_2;
  blink::mojom::WebBluetoothResult result_2 =
      RequestScanningStartAndSimulatePromptEvent(
          *filter_2, &client_2, BluetoothScanningPrompt::Event::kAllow);
  EXPECT_EQ(result_2, blink::mojom::WebBluetoothResult::SUCCESS);
  EXPECT_TRUE(service_ptr_->AreScanFiltersAllowed(filters_2));
  EXPECT_FALSE(client_2.on_connection_error_called());

  blink::mojom::WebBluetoothLeScanFilterPtr filter_3 =
      CreateScanFilter("e", "f");
  std::optional<WebBluetoothServiceImpl::ScanFilters> filters_3;
  filters_3.emplace();
  filters_3->push_back(filter_3.Clone());
  FakeWebBluetoothAdvertisementClient client_3;
  blink::mojom::WebBluetoothResult result_3 =
      RequestScanningStartAndSimulatePromptEvent(
          *filter_3, &client_3, BluetoothScanningPrompt::Event::kBlock);
  EXPECT_EQ(blink::mojom::WebBluetoothResult::SCANNING_BLOCKED, result_3);
  EXPECT_FALSE(service_ptr_->AreScanFiltersAllowed(filters_3));

  // The previously granted Bluetooth scanning permission should be revoked.
  EXPECT_FALSE(service_ptr_->AreScanFiltersAllowed(filters_1));
  EXPECT_FALSE(service_ptr_->AreScanFiltersAllowed(filters_2));

  base::RunLoop().RunUntilIdle();

  // All existing scanning clients are disconnected.
  EXPECT_TRUE(client_1.on_connection_error_called());
  EXPECT_TRUE(client_2.on_connection_error_called());
  EXPECT_TRUE(client_3.on_connection_error_called());
}

TEST_F(WebBluetoothServiceImplTest,
       RemoteServerConnectSeedsMaxWriteWithoutResponseSize) {
  const blink::WebBluetoothDeviceId device_id =
      AddTestDevice(battery_device_bundle());
  battery_device_bundle().device().SetMtu(258);

  const auto [result, max_write_without_response_size] =
      ConnectToDevice(device_id);
  EXPECT_EQ(result, WebBluetoothResult::SUCCESS);
  EXPECT_EQ(max_write_without_response_size, 255u);
}

TEST_F(WebBluetoothServiceImplTest,
       RemoteServerConnectSeedsDefaultMaxWriteWithoutResponseSize) {
  const blink::WebBluetoothDeviceId device_id =
      AddTestDevice(battery_device_bundle());

  const auto [result, max_write_without_response_size] =
      ConnectToDevice(device_id);
  EXPECT_EQ(result, WebBluetoothResult::SUCCESS);
  // 20 is the default ATT_MTU of 23 octets minus the 3-octet ATT Write
  // Command header, used when the platform does not report an MTU.
  EXPECT_EQ(max_write_without_response_size, 20u);
}

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_APPLE) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
TEST_F(WebBluetoothServiceImplTest,
       DeviceMTUChangedUpdatesMaxWriteWithoutResponseSizeClient) {
  const blink::WebBluetoothDeviceId device_id =
      AddTestDevice(battery_device_bundle());

  ASSERT_EQ(ConnectToDevice(device_id).first, WebBluetoothResult::SUCCESS);

  base::RunLoop run_loop;
  server_client_.set_max_write_without_response_size_callback(
      run_loop.QuitClosure());
  adapter_->NotifyDeviceMTUChanged(&battery_device_bundle().device(), 517);
  run_loop.Run();

  EXPECT_EQ(server_client_.max_write_without_response_size(), 514u);
}
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_APPLE) ||
        // BUILDFLAG(IS_CHROMEOS) ||
        // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

TEST_F(WebBluetoothServiceImplTest,
       ReadCharacteristicValueErrorWithValueIgnored) {
  // The contract for calls accepting a
  // BluetoothRemoteGattCharacteristic::ValueCallback callback argument is that
  // when an error occurs, value must be ignored. This test verifies that
  // WebBluetoothServiceImpl::OnCharacteristicReadValue honors that contract
  // and will not pass a value to its callback
  // (a RemoteCharacteristicReadValueCallback instance) when an error occurs
  // with a non-empty value array.
  const std::vector<uint8_t> read_error_value = {1, 2, 3};
  bool callback_called = false;
  const std::string characteristic_instance_id = "fake-id";
  service_ptr_->OnCharacteristicReadValue(
      characteristic_instance_id,
      base::BindLambdaForTesting(
          [&callback_called](blink::mojom::WebBluetoothResult result,
                             base::span<const uint8_t> value) {
            callback_called = true;
            EXPECT_EQ(
                blink::mojom::WebBluetoothResult::GATT_OPERATION_IN_PROGRESS,
                result);
            EXPECT_TRUE(value.empty());
          }),
      device::BluetoothGattService::GattErrorCode::kInProgress,
      read_error_value);
  EXPECT_TRUE(callback_called);

  // This test doesn't invoke any methods of the mock adapter. Allow it to be
  // leaked without producing errors.
  Mock::AllowLeak(adapter_.get());
}

#if PAIR_BLUETOOTH_ON_DEMAND()
TEST_F(WebBluetoothServiceImplTest, ReadCharacteristicValueNotAuthorized) {
  const std::vector<uint8_t> read_error_value = {1, 2, 3};
  bool read_value_callback_called = false;

  RegisterTestCharacteristic();
  const FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();

  MockWebBluetoothPairingManager* pairing_manager =
      new MockWebBluetoothPairingManager();
  service_ptr_->SetPairingManagerForTesting(
      std::unique_ptr<WebBluetoothPairingManager>(pairing_manager));

  EXPECT_CALL(*pairing_manager, PairForCharacteristicReadValue(_, _)).Times(1);

  service_ptr_->OnCharacteristicReadValue(
      test_characteristic.GetIdentifier(),
      base::BindLambdaForTesting(
          [&read_value_callback_called](blink::mojom::WebBluetoothResult result,
                                        base::span<const uint8_t> value) {
            read_value_callback_called = true;
            EXPECT_EQ(blink::mojom::WebBluetoothResult::GATT_NOT_AUTHORIZED,
                      result);
            EXPECT_TRUE(value.empty());
          }),
      device::BluetoothGattService::GattErrorCode::kNotAuthorized,
      read_error_value);
  EXPECT_FALSE(read_value_callback_called);
}

TEST_F(WebBluetoothServiceImplTest, IncompletePairingOnShutdown) {
  RegisterTestCharacteristic();

  EXPECT_CALL(battery_device_bundle().characteristic(),
              ReadRemoteCharacteristic_(_))
      .WillOnce(base::test::RunOnceCallback<0>(
          device::BluetoothGattService::GattErrorCode::kNotAuthorized,
          std::vector<uint8_t>()));

  base::MockCallback<
      WebBluetoothServiceImpl::RemoteCharacteristicReadValueCallback>
      callback;

  // The pairing is never completed so the callback won't be run before the
  // test ends.
  EXPECT_CALL(callback, Run(_, _)).Times(0);

  service_ptr_->RemoteCharacteristicReadValue(
      battery_device_bundle().characteristic().GetIdentifier(), callback.Get());

  // Simulate the WebBluetoothServiceImpl being destroyed due to a navigation or
  // tab closure while the pairing request is in progress.
  DeleteService();
}

TEST_F(WebBluetoothServiceImplTest,
       DeferredStartsFailOnNotAuthorizedWithPairing) {
  RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();
  test_characteristic.DeferNextStartNotification(
      device::BluetoothGattService::GattErrorCode::kNotAuthorized);

  auto pairing_manager =
      std::make_unique<NiceMock<MockWebBluetoothPairingManager>>();
  EXPECT_CALL(*pairing_manager, PairForCharacteristicStartNotifications(
                                    test_characteristic.GetIdentifier(), _, _))
      .Times(1);
  service_ptr_->SetPairingManagerForTesting(std::move(pairing_manager));

  RecordingWebBluetoothCharacteristicClient client1;
  base::test::TestFuture<WebBluetoothResult> start_future1;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      client1.BindNewEndpointClientAndPassRemote(),
      start_future1.GetCallback());

  RecordingWebBluetoothCharacteristicClient client2;
  base::test::TestFuture<WebBluetoothResult> start_future2;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      client2.BindNewEndpointClientAndPassRemote(),
      start_future2.GetCallback());

  test_characteristic.ResumeDeferredStartNotification();

  EXPECT_FALSE(start_future1.IsReady());
  EXPECT_EQ(start_future2.Get(), WebBluetoothResult::GATT_NOT_AUTHORIZED);
}
#endif  // PAIR_BLUETOOTH_ON_DEMAND()

TEST_F(WebBluetoothServiceImplTest, StopNotificationsWhileStartInFlight) {
  RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();
  test_characteristic.DeferNextStartNotification(/*error_code=*/std::nullopt);

  RecordingWebBluetoothCharacteristicClient client;
  base::test::TestFuture<WebBluetoothResult> start_future;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      client.BindNewEndpointClientAndPassRemote(), start_future.GetCallback());

  base::RunLoop stop_loop;
  RemoteCharacteristicStopNotifications(test_characteristic.GetIdentifier(),
                                        stop_loop.QuitClosure());
  stop_loop.Run();

  test_characteristic.ResumeDeferredStartNotification();
  EXPECT_EQ(start_future.Get(), WebBluetoothResult::SUCCESS);
}

TEST_F(WebBluetoothServiceImplTest, DeferredStartNotifySession) {
  RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();

  // Test both failing.
  {
    base::RunLoop run_loop;
    int outstanding_callbacks = 2;

    test_characteristic.DeferNextStartNotification(
        BluetoothGattService::GattErrorCode::kFailed);

    auto callback = base::BindLambdaForTesting(
        [&run_loop, &outstanding_callbacks](WebBluetoothResult result) {
          EXPECT_EQ(result, WebBluetoothResult::GATT_UNKNOWN_FAILURE);
          if (--outstanding_callbacks == 0) {
            run_loop.Quit();
          }
        });
    service_ptr_->RemoteCharacteristicStartNotifications(
        test_characteristic.GetIdentifier(),
        BindCharacteristicClientAndPassRemote(), callback);

    service_ptr_->RemoteCharacteristicStartNotifications(
        test_characteristic.GetIdentifier(),
        BindCharacteristicClientAndPassRemote(), callback);

    test_characteristic.ResumeDeferredStartNotification();

    run_loop.Run();
  }

  // Test both succeeding.
  {
    base::RunLoop run_loop;
    int outstanding_callbacks = 2;

    test_characteristic.DeferNextStartNotification(
        /*error_code=*/std::nullopt);

    auto callback = base::BindLambdaForTesting(
        [&run_loop, &outstanding_callbacks](WebBluetoothResult result) {
          EXPECT_EQ(result, WebBluetoothResult::SUCCESS);
          if (--outstanding_callbacks == 0) {
            run_loop.Quit();
          }
        });
    service_ptr_->RemoteCharacteristicStartNotifications(
        test_characteristic.GetIdentifier(),
        BindCharacteristicClientAndPassRemote(), callback);

    service_ptr_->RemoteCharacteristicStartNotifications(
        test_characteristic.GetIdentifier(),
        BindCharacteristicClientAndPassRemote(), callback);

    test_characteristic.ResumeDeferredStartNotification();

    run_loop.Run();
  }
}

TEST_F(WebBluetoothServiceImplTest, StartNotificationsBlocklisted) {
  RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();

  BluetoothBlocklist::Get().Add(test_characteristic.GetUUID(),
                                BluetoothBlocklist::Value::EXCLUDE_READS);

  base::test::TestFuture<WebBluetoothResult> future;
  service_ptr_->RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      BindCharacteristicClientAndPassRemote(), future.GetCallback());

  EXPECT_EQ(future.Get(), WebBluetoothResult::BLOCKLISTED_READ);

  BluetoothBlocklist::Get().ResetToDefaultValuesForTest();
}

TEST_F(WebBluetoothServiceImplTest, DeviceGattServicesDiscoveryTimeout) {
  const auto battery_device_id = AddTestDevice(battery_device_bundle());

  auto& device = battery_device_bundle_->device();
  device.SetGattServicesDiscoveryComplete(false);

  TestFuture<WebBluetoothResult,
             std::optional<std::vector<WebBluetoothRemoteGATTServicePtr>>>
      get_primary_services_future;
  service_ptr_->RemoteServerGetPrimaryServices(
      battery_device_id, WebBluetoothGATTQueryQuantity::SINGLE,
      battery_device_bundle().service().GetUUID(),
      get_primary_services_future.GetCallback());
  device.SetConnected(false);
  service_ptr_->DeviceChanged(device.GetAdapter(), &device);
  EXPECT_EQ(get_primary_services_future.Get<0>(),
            blink::mojom::WebBluetoothResult::NO_SERVICES_FOUND);
}

TEST_F(WebBluetoothServiceImplTest, DeviceDisconnected) {
  const auto battery_device_id = AddTestDevice(battery_device_bundle());

  auto& device = battery_device_bundle_->device();
  device.SetConnected(false);

  TestFuture<WebBluetoothResult,
             std::optional<std::vector<WebBluetoothRemoteGATTServicePtr>>>
      get_primary_services_future;
  service_ptr_->RemoteServerGetPrimaryServices(
      battery_device_id, WebBluetoothGATTQueryQuantity::SINGLE,
      battery_device_bundle().service().GetUUID(),
      get_primary_services_future.GetCallback());
  EXPECT_EQ(get_primary_services_future.Get<0>(),
            blink::mojom::WebBluetoothResult::NO_SERVICES_FOUND);
}

TEST_F(WebBluetoothServiceImplTest, RejectOpaqueOrigin) {
  // Create a fake dispatch context to trigger a bad message in.
  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;

  auto response_headers =
      base::MakeRefCounted<net::HttpResponseHeaders>(std::string());
  response_headers->SetHeader("Content-Security-Policy",
                              "sandbox allow-scripts");
  // The WebBluetoothService lifetime is tied to the document it was created in.
  // A navigation is going to remove it. So it must be cleared to avoid the
  // pointer to dangle.
  service_ptr_ = nullptr;

  auto navigation_simulator = NavigationSimulator::CreateRendererInitiated(
      GURL("http://whatever.com"), main_test_rfh());
  navigation_simulator->SetResponseHeaders(response_headers);
  navigation_simulator->Start();
  navigation_simulator->Commit();

  mojo::Remote<blink::mojom::WebBluetoothService> service;
  WebBluetoothServiceImpl::BindIfAllowed(contents()->GetPrimaryMainFrame(),
                                         service.BindNewPipeAndPassReceiver());

  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "Web Bluetooth is not allowed from an opaque origin.");
}

TEST_F(WebBluetoothServiceImplTest, TwoWatchAdvertisementsReqSuccess) {
  TestFuture<WebBluetoothResult> future1;
  TestFuture<WebBluetoothResult> future2;

  const auto battry_device_id = AddTestDevice(battery_device_bundle());
  const auto heart_rate_device_id = AddTestDevice(heart_rate_device_bundle());

  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote1;
  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote2;

  battery_device_bundle().advertisement_client().BindReceiver(
      client_remote1.InitWithNewEndpointAndPassReceiver());
  heart_rate_device_bundle().advertisement_client().BindReceiver(
      client_remote2.InitWithNewEndpointAndPassReceiver());

  // Install SUCCESS result for StartScanWithFilter
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);

  service_ptr_->WatchAdvertisementsForDevice(
      battry_device_id, std::move(client_remote1), future1.GetCallback());
  service_ptr_->WatchAdvertisementsForDevice(
      heart_rate_device_id, std::move(client_remote2), future2.GetCallback());

  EXPECT_EQ(future1.Get(), WebBluetoothResult::SUCCESS);
  EXPECT_EQ(future2.Get(), WebBluetoothResult::SUCCESS);

  // StopScan call from device::BluetoothDiscoverySession dtor is expected while
  // tearing down the test.
  EXPECT_CALL(*adapter_, StopScan).Times(1);
}

TEST_F(WebBluetoothServiceImplTest, TwoWatchAdvertisementsReqFail) {
  TestFuture<WebBluetoothResult> future1;
  TestFuture<WebBluetoothResult> future2;

  const auto battry_device_id = AddTestDevice(battery_device_bundle());
  const auto heart_rate_device_id = AddTestDevice(heart_rate_device_bundle());

  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote1;
  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote2;

  battery_device_bundle().advertisement_client().BindReceiver(
      client_remote1.InitWithNewEndpointAndPassReceiver());
  heart_rate_device_bundle().advertisement_client().BindReceiver(
      client_remote2.InitWithNewEndpointAndPassReceiver());

  // Install FAILED result for StartScanWithFilter
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::FAILED);

  service_ptr_->WatchAdvertisementsForDevice(
      battry_device_id, std::move(client_remote1), future1.GetCallback());
  service_ptr_->WatchAdvertisementsForDevice(
      heart_rate_device_id, std::move(client_remote2), future2.GetCallback());

  EXPECT_EQ(future1.Get(), WebBluetoothResult::NO_BLUETOOTH_ADAPTER);
  EXPECT_EQ(future2.Get(), WebBluetoothResult::NO_BLUETOOTH_ADAPTER);
}

TEST_F(WebBluetoothServiceImplTest,
       WatchAdvertisementsReqAbortedWhenTabHidden) {
  TestFuture<WebBluetoothResult> future;

  const auto battery_device_id = AddTestDevice(battery_device_bundle());

  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote;

  battery_device_bundle().advertisement_client().BindReceiver(
      client_remote.InitWithNewEndpointAndPassReceiver());

  // Install SUCCESS result for StartScanWithFilter
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);

  service_ptr_->WatchAdvertisementsForDevice(
      battery_device_id, std::move(client_remote), future.GetCallback());

  contents()->SetVisibilityAndNotifyObservers(Visibility::HIDDEN);

  EXPECT_EQ(future.Get(), WebBluetoothResult::WATCH_ADVERTISEMENTS_ABORTED);
}

TEST_F(WebBluetoothServiceImplTest,
       SecWatchAdvertisementsReqAfterFirstSuccess) {
  // Install SUCCESS result for StartScanWithFilter
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);

  TestFuture<WebBluetoothResult> future1;
  const auto battry_device_id = AddTestDevice(battery_device_bundle());
  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote1;
  battery_device_bundle().advertisement_client().BindReceiver(
      client_remote1.InitWithNewEndpointAndPassReceiver());
  service_ptr_->WatchAdvertisementsForDevice(
      battry_device_id, std::move(client_remote1), future1.GetCallback());
  EXPECT_EQ(future1.Get(), WebBluetoothResult::SUCCESS);

  // When second watchAdvertisements request comes in and there is an active
  // discovery session, it should get SUCCESS result directly.
  TestFuture<WebBluetoothResult> future2;
  const auto heart_rate_device_id = AddTestDevice(heart_rate_device_bundle());
  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote2;
  heart_rate_device_bundle().advertisement_client().BindReceiver(
      client_remote2.InitWithNewEndpointAndPassReceiver());

  // Install FAILED result for StartScanWithFilter.
  // This is to ensure that the second request succeed for an active discovery
  // session instead of going through entire StartScanWithFilter call.
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::FAILED);
  service_ptr_->WatchAdvertisementsForDevice(
      heart_rate_device_id, std::move(client_remote2), future2.GetCallback());
  EXPECT_EQ(future2.Get(), WebBluetoothResult::SUCCESS);

  // StopScan call from device::BluetoothDiscoverySession dtor is expected while
  // tearing down the test.
  EXPECT_CALL(*adapter_, StopScan).Times(1);
}

TEST_F(WebBluetoothServiceImplTest, ServiceDestroyedDuringAdapterAcquisition) {
  // Remove the adapter configured by the base test to ensure an async
  // AcquireAdapter flow.
  BluetoothAdapterFactoryWrapper::Get().SetBluetoothAdapterOverride(nullptr);

  // Due to the service being destroyed before acquisition, this adapter will
  // never receive these observer calls.
  EXPECT_CALL(*adapter_, AddObserver).Times(0);
  EXPECT_CALL(*adapter_, RemoveObserver).Times(0);

  BluetoothAdapterFactoryWrapper::Get().SetBluetoothAdapterOverride(adapter_);

  // Post a task that destroys the service during adapter acquisition.
  // This is a hack; destruction is normally implicitly triggered by
  // navigation or destruction of the frame itself, and not explicitly
  // like this test does.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        WebBluetoothServiceImpl::DeleteForCurrentDocument(
            &service_ptr_.ExtractAsDangling()->render_frame_host());
      }));

  // GetAvailability connects the Web Bluetooth service to the adapter,
  // running through the AcquireAdapter flow.
  TestFuture<bool> future_1;
  service_ptr_->GetAvailability(future_1.GetCallback());
  EXPECT_TRUE(future_1.Wait());
  BluetoothAdapterFactoryWrapper::Get().SetBluetoothAdapterOverride(nullptr);
}

class WebBluetoothServiceImplTestWithBaseAdapter
    : public RenderViewHostImplTestHarness,
      public WithParamInterface<bool> {
  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();

    // Set up a fake system adapter.
    base_adapter_ = base::MakeRefCounted<FakeBluetoothAdapter>();
    EXPECT_CALL(*base_adapter_, IsPresent()).WillRepeatedly(Return(true));
    BluetoothAdapterFactoryWrapper::Get().SetAdapterInternal(
        base_adapter_, /*is_override_adapter=*/false);

    // Hook up the test bluetooth delegate.
    old_browser_client_ = SetBrowserClientForTesting(&browser_client_);
    contents()->GetPrimaryMainFrame()->InitializeRenderFrameIfNeeded();

    // Navigate to a URL so that WebBluetoothServiceImpl::GetOrigin() returns a
    // valid origin. This is required when checking for Bluetooth permissions.
    constexpr char kTestURL[] = "https://my-battery-level.com";
    NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                      GURL(kTestURL));

    // Set up an adapter.
    mojo::PendingReceiver<blink::mojom::WebBluetoothService> receiver =
        service_.BindNewPipeAndPassReceiver();
    service_ptr_ = WebBluetoothServiceImpl::CreateForTesting(
        contents()->GetPrimaryMainFrame(), std::move(receiver));

    // GetAvailability connects the Web Bluetooth service to the adapter. Call
    // it twice in parallel to exercise what happens when multiple requests to
    // acquire the BluetoothAdapter are in flight.
    TestFuture<bool> future_1;
    TestFuture<bool> future_2;
    service_ptr_->GetAvailability(future_1.GetCallback());
    service_ptr_->GetAvailability(future_2.GetCallback());
    EXPECT_TRUE(future_1.Wait());
    EXPECT_TRUE(future_2.Wait());
  }

  void TearDown() override {
    base_adapter_.reset();
    service_ptr_ = nullptr;
    SetBrowserClientForTesting(old_browser_client_);
    RenderViewHostImplTestHarness::TearDown();
  }

 protected:
  scoped_refptr<FakeBluetoothAdapter> base_adapter_;
  raw_ptr<WebBluetoothServiceImpl> service_ptr_ = nullptr;
  mojo::Remote<blink::mojom::WebBluetoothService> service_;
  TestContentBrowserClient browser_client_;
  raw_ptr<ContentBrowserClient> old_browser_client_ = nullptr;
};

TEST_F(WebBluetoothServiceImplTestWithBaseAdapter,
       EmulatedAdapterRemovalRestoresOriginalAdapter) {
  // Confirm that the system adapter is being used.
  EXPECT_EQ(BluetoothAdapterFactoryWrapper::Get().GetAdapter(service_ptr_),
            base_adapter_);

  // Create an override adapter and configure to use it.
  scoped_refptr<FakeBluetoothAdapter> override_adapter_ =
      base::MakeRefCounted<FakeBluetoothAdapter>();
  EXPECT_CALL(*override_adapter_, IsPresent()).WillRepeatedly(Return(true));
  BluetoothAdapterFactoryWrapper::Get().SetBluetoothAdapterOverride(
      override_adapter_);

  // Confirm that the override adapter is being used.
  EXPECT_EQ(BluetoothAdapterFactoryWrapper::Get().GetAdapter(service_ptr_),
            override_adapter_);

  // Remove the override and confirm that it returns to the system adapter.
  BluetoothAdapterFactoryWrapper::Get().SetBluetoothAdapterOverride(nullptr);
  EXPECT_EQ(BluetoothAdapterFactoryWrapper::Get().GetAdapter(service_ptr_),
            base_adapter_);
}

TEST_F(WebBluetoothServiceImplTest,
       AdapterChangedCancelsActiveChooserAndPendingRequests) {
  contents()->GetPrimaryMainFrame()->SimulateUserActivation();
  SetChooserOnDestroyCallback(base::DoNothing());
  SetScanningPromptOnDestroyCallback(base::DoNothing());

  auto options = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  options->accept_all_devices = true;
  TestFuture<WebBluetoothResult, blink::mojom::WebBluetoothDevicePtr>
      device_future;
  RequestDevice(std::move(options), device_future.GetCallback());
  ASSERT_TRUE(HasDeviceChooserController());

  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);
  FakeWebBluetoothAdvertisementClient scan_client;
  TestFuture<WebBluetoothResult> scan_future;
  RequestScanningStart(scan_client, CreateScanFilter("a", "b"),
                       scan_future.GetCallback());
  EXPECT_TRUE(scanning_prompt_shown_.Wait());
  ASSERT_TRUE(HasScanningPromptController());

#if PAIR_BLUETOOTH_ON_DEMAND()
  auto pairing_manager =
      std::make_unique<NiceMock<MockWebBluetoothPairingManager>>();
  EXPECT_CALL(*pairing_manager, CancelPendingPairings()).Times(1);
  service_ptr_->SetPairingManagerForTesting(std::move(pairing_manager));
#endif  // PAIR_BLUETOOTH_ON_DEMAND()

  EXPECT_CALL(*adapter_, StopScan).Times(1);
  BluetoothAdapterFactoryWrapper::Get().SetBluetoothAdapterOverride(nullptr);

  EXPECT_EQ(device_future.Get<0>(), WebBluetoothResult::CHOOSER_CANCELLED);
  EXPECT_FALSE(device_future.Get<1>());
  EXPECT_FALSE(HasDeviceChooserController());
  EXPECT_FALSE(HasScanningPromptController());
  EXPECT_EQ(scan_future.Get(), WebBluetoothResult::PROMPT_CANCELED);
}

TEST_F(WebBluetoothServiceImplTest,
       AdapterChangedWithInFlightScanningDiscoveryDoesNotCrash) {
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);
  TestFuture<void> start_scan_complete;
  adapter_->SetOnStartScanCompleteCallback(start_scan_complete.GetCallback());

  FakeWebBluetoothAdvertisementClient scan_client;
  TestFuture<WebBluetoothResult> scan_future;
  RequestScanningStart(scan_client, CreateScanFilter("a", "b"),
                       scan_future.GetCallback());
  EXPECT_FALSE(scan_future.IsReady());

  BluetoothAdapterFactoryWrapper::Get().SetBluetoothAdapterOverride(nullptr);
  EXPECT_EQ(scan_future.Get(), WebBluetoothResult::NO_BLUETOOTH_ADAPTER);

  // Let the posted StartDiscoverySession completion callback run after
  // `OnAdapterChanged()` already drained `request_scanning_start_callback_`.
  EXPECT_CALL(*adapter_, StopScan).Times(1);
  EXPECT_TRUE(start_scan_complete.Wait());
  EXPECT_FALSE(HasScanningDiscoverySession());
}

TEST_F(WebBluetoothServiceImplTest,
       AdapterChangedSafeWhenChooserDestroysMultipleObservers) {
  TestRenderFrameHost* subframe =
      contents()->GetPrimaryMainFrame()->AppendChild("bluetooth_frame");
  subframe->InitializeRenderFrameIfNeeded();

  mojo::Remote<blink::mojom::WebBluetoothService> subframe_service_remote;
  WebBluetoothServiceImpl::CreateForTesting(
      subframe, subframe_service_remote.BindNewPipeAndPassReceiver());
  TestFuture<bool> subframe_availability;
  subframe_service_remote->GetAvailability(subframe_availability.GetCallback());
  EXPECT_TRUE(subframe_availability.Wait());

  bool destroyed = false;
  SetChooserOnDestroyCallback(base::BindLambdaForTesting([this, &destroyed]() {
    if (!destroyed) {
      destroyed = true;
      DestroyContentsFromPrompt();
    }
  }));

  contents()->GetPrimaryMainFrame()->SimulateUserActivation();
  auto main_options = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  main_options->accept_all_devices = true;
  TestFuture<WebBluetoothResult, blink::mojom::WebBluetoothDevicePtr>
      main_device_future;
  RequestDevice(std::move(main_options), main_device_future.GetCallback());

  subframe->SimulateUserActivation();
  auto sub_options = blink::mojom::WebBluetoothRequestDeviceOptions::New();
  sub_options->accept_all_devices = true;
  TestFuture<WebBluetoothResult, blink::mojom::WebBluetoothDevicePtr>
      sub_device_future;
  subframe_service_remote->RequestDevice(std::move(sub_options),
                                         sub_device_future.GetCallback());
  subframe_service_remote.FlushForTesting();

  // Removing the override adapter destroys the hosting WebContents during the
  // first chooser teardown, removing both services from `adapter_observers_`
  // while `SetAdapterInternal` iterates over them.
  BluetoothAdapterFactoryWrapper::Get().SetBluetoothAdapterOverride(nullptr);

  EXPECT_TRUE(contents_destroyed_.IsReady());
  EXPECT_FALSE(main_device_future.IsReady());
  EXPECT_FALSE(sub_device_future.IsReady());
}
// Regression test: the fast path in WatchAdvertisementsForDeviceImpl (when a
// discovery session already exists) must check device permission, matching the
// slow path in OnStartDiscoverySessionForWatchAdvertisements.
TEST_F(WebBluetoothServiceImplTest,
       WatchAdvertisementsFastPathChecksPermission) {
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);

  // First watch: slow path — creates the discovery session.
  // Copy the device_id (not a reference) because RemoveDevice() below will
  // erase the original from allowed_devices.
  auto device_id = AddTestDevice(battery_device_bundle());
  TestFuture<WebBluetoothResult> future1;
  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote1;
  battery_device_bundle().advertisement_client().BindReceiver(
      client_remote1.InitWithNewEndpointAndPassReceiver());
  service_ptr_->WatchAdvertisementsForDevice(
      device_id, std::move(client_remote1), future1.GetCallback());
  EXPECT_EQ(future1.Get(), WebBluetoothResult::SUCCESS);

  // Revoke device permission by removing it from allowed_devices.
  service_ptr_->allowed_devices().RemoveDevice(
      battery_device_bundle().device().GetAddress());

  // Second watch: fast path — session exists. Should be rejected because the
  // device permission was revoked.
  TestFuture<WebBluetoothResult> future2;
  FakeWebBluetoothAdvertisementClient second_client;
  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote2;
  second_client.BindReceiver(
      client_remote2.InitWithNewEndpointAndPassReceiver());
  service_ptr_->WatchAdvertisementsForDevice(
      device_id, std::move(client_remote2), future2.GetCallback());
  EXPECT_EQ(future2.Get(),
            WebBluetoothResult::NOT_ALLOWED_TO_ACCESS_ANY_SERVICE);

  EXPECT_CALL(*adapter_, StopScan).Times(1);
}

// Fixture with kWebBluetoothNewPermissionsBackend enabled.
class WebBluetoothServiceImplTestNewPermissionsBackend
    : public WebBluetoothServiceImplTest {
 public:
  WebBluetoothServiceImplTestNewPermissionsBackend() {
    feature_list_.InitAndEnableFeature(
        features::kWebBluetoothNewPermissionsBackend);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Same regression test as above but with the new permissions backend
// (BluetoothDelegate).
TEST_F(WebBluetoothServiceImplTestNewPermissionsBackend,
       WatchAdvertisementsFastPathChecksPermission) {
  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);

  // Grant permission via the delegate so the first watch succeeds.
  browser_client_.bluetooth_delegate()->set_has_device_permission(true);

  // First watch: slow path — creates the discovery session.
  auto device_id = AddTestDevice(battery_device_bundle());
  TestFuture<WebBluetoothResult> future1;
  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote1;
  battery_device_bundle().advertisement_client().BindReceiver(
      client_remote1.InitWithNewEndpointAndPassReceiver());
  service_ptr_->WatchAdvertisementsForDevice(
      device_id, std::move(client_remote1), future1.GetCallback());
  EXPECT_EQ(future1.Get(), WebBluetoothResult::SUCCESS);

  // Revoke device permission via the delegate.
  browser_client_.bluetooth_delegate()->set_has_device_permission(false);

  // Second watch: fast path — session exists. Should be rejected because the
  // device permission was revoked.
  TestFuture<WebBluetoothResult> future2;
  FakeWebBluetoothAdvertisementClient second_client;
  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      client_remote2;
  second_client.BindReceiver(
      client_remote2.InitWithNewEndpointAndPassReceiver());
  service_ptr_->WatchAdvertisementsForDevice(
      device_id, std::move(client_remote2), future2.GetCallback());
  EXPECT_EQ(future2.Get(),
            WebBluetoothResult::NOT_ALLOWED_TO_ACCESS_ANY_SERVICE);

  EXPECT_CALL(*adapter_, StopScan).Times(1);
}

#if PAIR_BLUETOOTH_ON_DEMAND()
TEST_F(WebBluetoothServiceImplTestNewPermissionsBackend,
       PairingActivePermissionRevoked) {
  // Grant permission via the delegate so registration succeeds.
  browser_client_.bluetooth_delegate()->set_has_device_permission(true);

  RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();
  test_characteristic.DeferNextStartNotification(
      device::BluetoothGattService::GattErrorCode::kNotAuthorized);

  auto pairing_manager =
      std::make_unique<NiceMock<MockWebBluetoothPairingManager>>();
  base::test::TestFuture<
      const std::string&,
      mojo::AssociatedRemote<blink::mojom::WebBluetoothCharacteristicClient>,
      RemoteCharacteristicStartNotificationsCallback>
      pairing_future;
  EXPECT_CALL(*pairing_manager, PairForCharacteristicStartNotifications(
                                    test_characteristic.GetIdentifier(), _, _))
      .WillOnce(base::test::InvokeFuture(pairing_future));
  service_ptr_->SetPairingManagerForTesting(std::move(pairing_manager));

  RecordingWebBluetoothCharacteristicClient client;
  base::test::TestFuture<WebBluetoothResult> start_future;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      client.BindNewEndpointClientAndPassRemote(), start_future.GetCallback());

  test_characteristic.ResumeDeferredStartNotification();
  auto [characteristic_id, pairing_client, pairing_callback] =
      pairing_future.Take();
  ASSERT_TRUE(pairing_callback);

  browser_client_.bluetooth_delegate()->set_has_device_permission(false);
  browser_client_.bluetooth_delegate()->RevokePermission(
      contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin());

  RemoteCharacteristicStartNotificationsInternal(characteristic_id,
                                                 std::move(pairing_client),
                                                 std::move(pairing_callback));

  EXPECT_EQ(start_future.Get(), WebBluetoothResult::GATT_NOT_AUTHORIZED);
}
#endif  // PAIR_BLUETOOTH_ON_DEMAND()

// Tests permission revocation behavior under both permission backends.
class WebBluetoothServiceImplPermissionRevocationTest
    : public WebBluetoothServiceImplTest {
 public:
  WebBluetoothServiceImplPermissionRevocationTest() {
    feature_list_.InitWithFeatureState(
        features::kWebBluetoothNewPermissionsBackend,
        new_permissions_backend_enabled());
  }

 protected:
  bool new_permissions_backend_enabled() const { return GetParam(); }

  void RevokeAllDevicePermissions() {
    browser_client_.bluetooth_delegate()->set_has_device_permission(false);
    browser_client_.bluetooth_delegate()->RevokePermission(
        contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         WebBluetoothServiceImplPermissionRevocationTest,
                         ::testing::Bool(),
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return info.param ? "NewPermissionsBackend"
                                             : "LegacyPermissionsBackend";
                         });

// Verifies that an active notify session in
// characteristic_id_to_notify_session_ stops delivering values once permission
// is revoked.
TEST_P(WebBluetoothServiceImplPermissionRevocationTest,
       NotifySessionPurgedOnPermissionRevoked) {
  // Grant permission via the delegate so registration and notifications
  // succeed.
  browser_client_.bluetooth_delegate()->set_has_device_permission(true);

  RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();

  RecordingWebBluetoothCharacteristicClient client;
  base::test::TestFuture<WebBluetoothResult> start_future;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      client.BindNewEndpointClientAndPassRemote(), start_future.GetCallback());
  EXPECT_EQ(start_future.Get(), WebBluetoothResult::SUCCESS);

  // Send a GATT characteristic value changed event before revocation to verify
  // notifications are actively received.
  base::test::TestFuture<void> value_future;
  client.SetValueChangeCallback(value_future.GetRepeatingCallback());
  const std::vector<uint8_t> initial_value = {1, 2, 3};
  GattCharacteristicValueChanged(adapter_.get(), &test_characteristic,
                                 initial_value);
  EXPECT_TRUE(value_future.Wait());

  EXPECT_EQ(client.received_values().size(), 1u);
  EXPECT_EQ(client.received_values()[0], initial_value);

  // Consume the signal; under the legacy backend a second one arrives below.
  value_future.Clear();

  RevokeAllDevicePermissions();

  // Send a second GATT characteristic value changed event.
  const std::vector<uint8_t> post_revoke_value = {4, 5, 6};
  GattCharacteristicValueChanged(adapter_.get(), &test_characteristic,
                                 post_revoke_value);
  FlushNotificationDelivery();

  EXPECT_FALSE(HasNotifySession(test_characteristic.GetIdentifier()));
  EXPECT_EQ(client.received_values().size(), 1u);
}

// Verifies that a start notification request whose session is still being
// acquired is failed with GATT_NOT_AUTHORIZED, and that the session which
// arrives afterwards is not resurrected.
TEST_P(WebBluetoothServiceImplPermissionRevocationTest,
       InFlightStartNotificationOnPermissionRevoked) {
  browser_client_.bluetooth_delegate()->set_has_device_permission(true);

  RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();
  test_characteristic.DeferNextStartNotification(/*error_code=*/std::nullopt);

  RecordingWebBluetoothCharacteristicClient client;
  base::test::TestFuture<WebBluetoothResult> start_future;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      client.BindNewEndpointClientAndPassRemote(), start_future.GetCallback());

  RevokeAllDevicePermissions();

  EXPECT_EQ(start_future.Get(), WebBluetoothResult::GATT_NOT_AUTHORIZED);
  EXPECT_FALSE(HasNotifySession(test_characteristic.GetIdentifier()));

  // The adapter finishes acquiring the session after the revocation.
  test_characteristic.ResumeDeferredStartNotification();

  FlushNotificationDelivery();
  EXPECT_FALSE(HasNotifySession(test_characteristic.GetIdentifier()));
}

// Verifies that requests queued in characteristic_id_to_deferred_start_ behind
// an in-flight session acquisition are also failed on revocation.
TEST_P(WebBluetoothServiceImplPermissionRevocationTest,
       DeferredStartNotificationOnPermissionRevoked) {
  browser_client_.bluetooth_delegate()->set_has_device_permission(true);

  RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();
  test_characteristic.DeferNextStartNotification(/*error_code=*/std::nullopt);

  // The first request goes in flight and holds the notify session slot.
  RecordingWebBluetoothCharacteristicClient client1;
  base::test::TestFuture<WebBluetoothResult> start_future1;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      client1.BindNewEndpointClientAndPassRemote(),
      start_future1.GetCallback());

  // A second request for the same characteristic is deferred behind it.
  RecordingWebBluetoothCharacteristicClient client2;
  base::test::TestFuture<WebBluetoothResult> start_future2;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      client2.BindNewEndpointClientAndPassRemote(),
      start_future2.GetCallback());

  RevokeAllDevicePermissions();

  EXPECT_EQ(start_future1.Get(), WebBluetoothResult::GATT_NOT_AUTHORIZED);
  EXPECT_EQ(start_future2.Get(), WebBluetoothResult::GATT_NOT_AUTHORIZED);
}

// Verifies that a GATT connection which is still being established is dropped
// rather than handed to the renderer when permission is revoked mid-connect.
TEST_P(WebBluetoothServiceImplPermissionRevocationTest,
       PendingConnectionCancelledOnPermissionRevoked) {
  browser_client_.bluetooth_delegate()->set_has_device_permission(true);
  const auto device_id = AddTestDevice(battery_device_bundle());

  // Capture the connection callback so the connection stays pending across the
  // revocation.
  base::test::TestFuture<BluetoothDevice::GattConnectionCallback,
                         std::optional<BluetoothUUID>>
      connection_future;
  EXPECT_CALL(battery_device_bundle().device(), CreateGattConnection)
      .WillOnce(base::test::InvokeFuture(connection_future));

  FakeWebBluetoothServerClient server_client;
  base::test::TestFuture<WebBluetoothResult, uint16_t> connect_future;
  RemoteServerConnect(device_id, server_client.BindNewEndpointAndPassRemote(),
                      connect_future.GetCallback());

  RevokeAllDevicePermissions();

  // The adapter completes the connection after the permission was revoked.
  auto [connection_callback, service_uuid] = connection_future.Take();
  std::move(connection_callback)
      .Run(std::make_unique<NiceMock<device::MockBluetoothGattConnection>>(
               adapter_, battery_device_bundle().device().GetAddress()),
           /*error_code=*/std::nullopt);

  // Pruning pending_connection_device_ids_ makes OnCreateGATTConnection drop
  // the connection instead of handing it to the renderer.
  EXPECT_EQ(connect_future.Get<0>(), WebBluetoothResult::CONNECT_CONN_FAILED);
}

TEST_F(WebBluetoothServiceImplTest,
       RemoteDescriptorReadValue_ParentCharacteristicBlocklisted) {
  RegisterTestCharacteristic();

  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();

  auto mock_descriptor =
      std::make_unique<testing::NiceMock<device::MockBluetoothGattDescriptor>>(
          &test_characteristic, "test_descriptor_id",
          kCharacteristicUserDescriptionDescriptorUUID,
          device::BluetoothRemoteGattCharacteristic::PERMISSION_NONE);

  test_characteristic.AddMockDescriptor(std::move(mock_descriptor));

  base::test::TestFuture<
      WebBluetoothResult,
      std::optional<
          std::vector<blink::mojom::WebBluetoothRemoteGATTDescriptorPtr>>>
      get_descriptors_future;
  service_ptr_->RemoteCharacteristicGetDescriptors(
      test_characteristic.GetIdentifier(),
      WebBluetoothGATTQueryQuantity::SINGLE, std::nullopt,
      get_descriptors_future.GetCallback());

  EXPECT_EQ(get_descriptors_future.Get<0>(), WebBluetoothResult::SUCCESS);

  const auto& descriptors = get_descriptors_future.Get<1>();
  ASSERT_TRUE(descriptors.has_value());
  ASSERT_FALSE(descriptors->empty());
  std::string descriptor_instance_id = descriptors->at(0)->instance_id;

  BluetoothBlocklist::Get().Add(test_characteristic.GetUUID(),
                                BluetoothBlocklist::Value::EXCLUDE_READS);

  base::test::TestFuture<WebBluetoothResult, std::vector<uint8_t>> read_future;
  service_ptr_->RemoteDescriptorReadValue(
      descriptor_instance_id,
      base::BindLambdaForTesting(
          [&read_future](WebBluetoothResult result,
                         base::span<const uint8_t> value) {
            read_future.SetValue(
                result, std::vector<uint8_t>(value.begin(), value.end()));
          }));

  EXPECT_EQ(read_future.Get<0>(), WebBluetoothResult::BLOCKLISTED_READ);
}

TEST_F(WebBluetoothServiceImplTest,
       RemoteDescriptorWriteValue_ParentCharacteristicBlocklisted) {
  RegisterTestCharacteristic();

  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();

  auto mock_descriptor =
      std::make_unique<testing::NiceMock<device::MockBluetoothGattDescriptor>>(
          &test_characteristic, "test_descriptor_id",
          kCharacteristicUserDescriptionDescriptorUUID,
          device::BluetoothRemoteGattCharacteristic::PERMISSION_NONE);

  test_characteristic.AddMockDescriptor(std::move(mock_descriptor));

  base::test::TestFuture<
      WebBluetoothResult,
      std::optional<
          std::vector<blink::mojom::WebBluetoothRemoteGATTDescriptorPtr>>>
      get_descriptors_future;
  service_ptr_->RemoteCharacteristicGetDescriptors(
      test_characteristic.GetIdentifier(),
      WebBluetoothGATTQueryQuantity::SINGLE, std::nullopt,
      get_descriptors_future.GetCallback());

  EXPECT_EQ(get_descriptors_future.Get<0>(), WebBluetoothResult::SUCCESS);

  const auto& descriptors = get_descriptors_future.Get<1>();
  ASSERT_TRUE(descriptors.has_value());
  ASSERT_FALSE(descriptors->empty());
  std::string descriptor_instance_id = descriptors->at(0)->instance_id;

  BluetoothBlocklist::Get().Add(test_characteristic.GetUUID(),
                                BluetoothBlocklist::Value::EXCLUDE_WRITES);

  std::vector<uint8_t> value = {1, 2, 3};
  base::test::TestFuture<WebBluetoothResult> write_future;
  service_ptr_->RemoteDescriptorWriteValue(descriptor_instance_id, value,
                                           write_future.GetCallback());

  EXPECT_EQ(write_future.Get(), WebBluetoothResult::BLOCKLISTED_WRITE);
}

TEST_F(WebBluetoothServiceImplTest, ForgetDevice_NotAllowed) {
  blink::WebBluetoothDeviceId device_id =
      AddTestDevice(battery_device_bundle());
  EXPECT_FALSE(GetAllowedDeviceAddress(device_id).empty());

  browser_client_.bluetooth_delegate()->set_may_use_bluetooth(false);

  base::test::TestFuture<void> future;
  ForgetDevice(device_id, future.GetCallback());
  EXPECT_TRUE(future.Wait());

  // The device should STILL be in allowed devices because ForgetDevice should
  // return early.
  EXPECT_FALSE(GetAllowedDeviceAddress(device_id).empty());
}

TEST_F(WebBluetoothServiceImplTest, ForgetDevice_CleansUpNotifySessions) {
  const blink::WebBluetoothDeviceId device_id = RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();

  RecordingWebBluetoothCharacteristicClient client;
  base::test::TestFuture<WebBluetoothResult> start_future;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      client.BindNewEndpointClientAndPassRemote(), start_future.GetCallback());
  EXPECT_EQ(start_future.Get(), WebBluetoothResult::SUCCESS);

  base::test::TestFuture<void> value_future;
  client.SetValueChangeCallback(value_future.GetRepeatingCallback());
  const std::vector<uint8_t> initial_value = {1, 2, 3};
  GattCharacteristicValueChanged(adapter_.get(), &test_characteristic,
                                 initial_value);
  EXPECT_TRUE(value_future.Wait());
  EXPECT_EQ(client.received_values().size(), 1u);
  EXPECT_EQ(client.received_values()[0], initial_value);

  EXPECT_FALSE(GetAllowedDeviceAddress(device_id).empty());
  EXPECT_TRUE(HasNotifySession(test_characteristic.GetIdentifier()));

  base::test::TestFuture<void> forget_future;
  ForgetDevice(device_id, forget_future.GetCallback());
  EXPECT_TRUE(forget_future.Wait());

  EXPECT_TRUE(GetAllowedDeviceAddress(device_id).empty());
  EXPECT_FALSE(HasNotifySession(test_characteristic.GetIdentifier()));

  const std::vector<uint8_t> post_forget_value = {4, 5, 6};
  GattCharacteristicValueChanged(adapter_.get(), &test_characteristic,
                                 post_forget_value);
  FlushNotificationDelivery();

  EXPECT_EQ(client.received_values().size(), 1u);
}

TEST_F(WebBluetoothServiceImplTest, ForgetDevice_ClosesGattConnection) {
  const blink::WebBluetoothDeviceId device_id =
      AddTestDevice(battery_device_bundle());

  EXPECT_CALL(battery_device_bundle().device(), CreateGattConnection)
      .WillOnce([&](BluetoothDevice::GattConnectionCallback callback,
                    std::optional<BluetoothUUID> service_uuid) {
        std::move(callback).Run(
            std::make_unique<NiceMock<device::MockBluetoothGattConnection>>(
                adapter_, battery_device_bundle().device().GetAddress()),
            /*error_code=*/std::nullopt);
      });

  FakeWebBluetoothServerClient server_client;
  base::test::TestFuture<WebBluetoothResult, uint16_t> connect_future;
  RemoteServerConnect(device_id, server_client.BindNewEndpointAndPassRemote(),
                      connect_future.GetCallback());
  EXPECT_EQ(connect_future.Get<0>(), WebBluetoothResult::SUCCESS);

  base::test::TestFuture<void> disconnected_future;
  server_client.SetDisconnectedCallback(disconnected_future.GetCallback());

  base::test::TestFuture<void> forget_future;
  ForgetDevice(device_id, forget_future.GetCallback());
  EXPECT_TRUE(forget_future.Wait());

  EXPECT_TRUE(disconnected_future.Wait());
}

TEST_F(WebBluetoothServiceImplTest,
       ForgetDevice_FailsInFlightStartNotification) {
  const blink::WebBluetoothDeviceId device_id = RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();
  test_characteristic.DeferNextStartNotification(/*error_code=*/std::nullopt);

  RecordingWebBluetoothCharacteristicClient client;
  base::test::TestFuture<WebBluetoothResult> start_future;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      client.BindNewEndpointClientAndPassRemote(), start_future.GetCallback());

  base::test::TestFuture<void> forget_future;
  ForgetDevice(device_id, forget_future.GetCallback());
  EXPECT_TRUE(forget_future.Wait());

  EXPECT_EQ(start_future.Get(), WebBluetoothResult::GATT_NOT_AUTHORIZED);
  EXPECT_FALSE(HasNotifySession(test_characteristic.GetIdentifier()));

  // The adapter finishes acquiring the session after the device was forgotten.
  test_characteristic.ResumeDeferredStartNotification();
  FlushNotificationDelivery();

  EXPECT_FALSE(HasNotifySession(test_characteristic.GetIdentifier()));
}

TEST_F(WebBluetoothServiceImplTest,
       ForgetDevice_FailsDeferredStartNotifications) {
  const blink::WebBluetoothDeviceId device_id = RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();
  test_characteristic.DeferNextStartNotification(/*error_code=*/std::nullopt);

  // The first request goes in flight; the second is queued behind it.
  RecordingWebBluetoothCharacteristicClient client1;
  base::test::TestFuture<WebBluetoothResult> start_future1;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      client1.BindNewEndpointClientAndPassRemote(),
      start_future1.GetCallback());

  RecordingWebBluetoothCharacteristicClient client2;
  base::test::TestFuture<WebBluetoothResult> start_future2;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      client2.BindNewEndpointClientAndPassRemote(),
      start_future2.GetCallback());

  base::test::TestFuture<void> forget_future;
  ForgetDevice(device_id, forget_future.GetCallback());
  EXPECT_TRUE(forget_future.Wait());

  EXPECT_EQ(start_future1.Get(), WebBluetoothResult::GATT_NOT_AUTHORIZED);
  EXPECT_EQ(start_future2.Get(), WebBluetoothResult::GATT_NOT_AUTHORIZED);
}

TEST_F(WebBluetoothServiceImplTest, RequestScanningStart_NotAllowed) {
  browser_client_.bluetooth_delegate()->set_may_use_bluetooth(false);

  FakeWebBluetoothAdvertisementClient client;
  base::test::TestFuture<WebBluetoothResult> future;
  RequestScanningStart(client,
                       CreateScanFilter(/*name=*/"battery", /*name_prefix=*/""),
                       future.GetCallback());
  EXPECT_EQ(future.Get(), WebBluetoothResult::WEB_BLUETOOTH_NOT_SUPPORTED);
}

TEST_F(WebBluetoothServiceImplTest,
       ClearBluetoothAllowedDevicesMapForOrigin_ClosesConnectionAndCleansUp) {
  ASSERT_FALSE(base::FeatureList::IsEnabled(
      features::kWebBluetoothNewPermissionsBackend));

  const blink::WebBluetoothDeviceId device_id = RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();

  auto [connect_result, max_write_size] = ConnectToDevice(device_id);
  EXPECT_EQ(connect_result, WebBluetoothResult::SUCCESS);

  RecordingWebBluetoothCharacteristicClient notify_client;
  TestFuture<WebBluetoothResult> start_future;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      notify_client.BindNewEndpointClientAndPassRemote(),
      start_future.GetCallback());
  EXPECT_EQ(start_future.Get(), WebBluetoothResult::SUCCESS);

  TestFuture<void> value_future;
  notify_client.SetValueChangeCallback(value_future.GetRepeatingCallback());
  const std::vector<uint8_t> initial_value = {1, 2, 3};
  GattCharacteristicValueChanged(adapter_.get(), &test_characteristic,
                                 initial_value);
  EXPECT_TRUE(value_future.Wait());
  EXPECT_EQ(notify_client.received_values().size(), 1u);

  adapter_->SetStartScanWithFilterResult(
      device::UMABluetoothDiscoverySessionOutcome::SUCCESS);
  mojo::PendingAssociatedRemote<blink::mojom::WebBluetoothAdvertisementClient>
      watch_client_remote;
  battery_device_bundle().advertisement_client().BindReceiver(
      watch_client_remote.InitWithNewEndpointAndPassReceiver());
  TestFuture<WebBluetoothResult> watch_future;
  WatchAdvertisementsForDevice(device_id, std::move(watch_client_remote),
                               watch_future.GetCallback());
  EXPECT_EQ(watch_future.Get(), WebBluetoothResult::SUCCESS);

  TestFuture<void> disconnected_future;
  server_client_.SetDisconnectedCallback(disconnected_future.GetCallback());
  EXPECT_CALL(*adapter_, StopScan).Times(1);

  const url::Origin origin =
      contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin();
  contents()
      ->GetPrimaryMainFrame()
      ->GetStoragePartition()
      ->ClearBluetoothAllowedDevicesMapForOrigin(origin);

  EXPECT_TRUE(disconnected_future.Wait());
  EXPECT_TRUE(GetAllowedDeviceAddress(device_id).empty());
  EXPECT_FALSE(HasNotifySession(test_characteristic.GetIdentifier()));

  const std::vector<uint8_t> post_clear_value = {4, 5, 6};
  GattCharacteristicValueChanged(adapter_.get(), &test_characteristic,
                                 post_clear_value);
  FlushNotificationDelivery();
  EXPECT_EQ(notify_client.received_values().size(), 1u);
}

TEST_F(WebBluetoothServiceImplTest,
       ClearBluetoothAllowedDevicesMapForOrigin_CancelsPendingWork) {
  ASSERT_FALSE(base::FeatureList::IsEnabled(
      features::kWebBluetoothNewPermissionsBackend));

  const blink::WebBluetoothDeviceId device_id = RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();
  test_characteristic.DeferNextStartNotification(/*error_code=*/std::nullopt);

  TestFuture<BluetoothDevice::GattConnectionCallback,
             std::optional<BluetoothUUID>>
      connection_future;
  EXPECT_CALL(battery_device_bundle().device(), CreateGattConnection)
      .WillOnce(base::test::InvokeFuture(connection_future));

  FakeWebBluetoothServerClient pending_server_client;
  TestFuture<WebBluetoothResult, uint16_t> connect_future;
  RemoteServerConnect(device_id,
                      pending_server_client.BindNewEndpointAndPassRemote(),
                      connect_future.GetCallback());

  RecordingWebBluetoothCharacteristicClient client1;
  TestFuture<WebBluetoothResult> start_future1;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      client1.BindNewEndpointClientAndPassRemote(),
      start_future1.GetCallback());

  RecordingWebBluetoothCharacteristicClient client2;
  TestFuture<WebBluetoothResult> start_future2;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      client2.BindNewEndpointClientAndPassRemote(),
      start_future2.GetCallback());

  const url::Origin origin =
      contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin();
  contents()
      ->GetPrimaryMainFrame()
      ->GetStoragePartition()
      ->ClearBluetoothAllowedDevicesMapForOrigin(origin);

  EXPECT_EQ(start_future1.Get(), WebBluetoothResult::GATT_NOT_AUTHORIZED);
  EXPECT_EQ(start_future2.Get(), WebBluetoothResult::GATT_NOT_AUTHORIZED);
  EXPECT_FALSE(HasNotifySession(test_characteristic.GetIdentifier()));

  // Completing the deferred notification and pending GATT connection after
  // revocation must not resurrect the session or hand a connection back.
  test_characteristic.ResumeDeferredStartNotification();
  FlushNotificationDelivery();
  EXPECT_FALSE(HasNotifySession(test_characteristic.GetIdentifier()));

  auto [connection_callback, service_uuid] = connection_future.Take();
  std::move(connection_callback)
      .Run(std::make_unique<NiceMock<device::MockBluetoothGattConnection>>(
               adapter_, battery_device_bundle().device().GetAddress()),
           /*error_code=*/std::nullopt);
  EXPECT_EQ(connect_future.Get<0>(), WebBluetoothResult::CONNECT_CONN_FAILED);
}

TEST_F(WebBluetoothServiceImplTest,
       ClearBluetoothAllowedDevicesMapForOrigin_IgnoresOtherOrigin) {
  ASSERT_FALSE(base::FeatureList::IsEnabled(
      features::kWebBluetoothNewPermissionsBackend));

  const blink::WebBluetoothDeviceId device_id = RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();

  auto [connect_result, max_write_size] = ConnectToDevice(device_id);
  EXPECT_EQ(connect_result, WebBluetoothResult::SUCCESS);

  RecordingWebBluetoothCharacteristicClient notify_client;
  TestFuture<WebBluetoothResult> start_future;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      notify_client.BindNewEndpointClientAndPassRemote(),
      start_future.GetCallback());
  EXPECT_EQ(start_future.Get(), WebBluetoothResult::SUCCESS);

  const url::Origin other_origin =
      url::Origin::Create(GURL("https://other-origin.com"));
  contents()
      ->GetPrimaryMainFrame()
      ->GetStoragePartition()
      ->ClearBluetoothAllowedDevicesMapForOrigin(other_origin);
  FlushNotificationDelivery();

  EXPECT_FALSE(server_client_.disconnected());
  EXPECT_FALSE(GetAllowedDeviceAddress(device_id).empty());
  EXPECT_TRUE(HasNotifySession(test_characteristic.GetIdentifier()));

  TestFuture<void> value_future;
  notify_client.SetValueChangeCallback(value_future.GetRepeatingCallback());
  const std::vector<uint8_t> value = {7, 8, 9};
  GattCharacteristicValueChanged(adapter_.get(), &test_characteristic, value);
  EXPECT_TRUE(value_future.Wait());
  EXPECT_EQ(notify_client.received_values().size(), 1u);
}

TEST_F(WebBluetoothServiceImplTest,
       ClearBluetoothAllowedDevicesMap_ClosesConnectionAndCleansUp) {
  ASSERT_FALSE(base::FeatureList::IsEnabled(
      features::kWebBluetoothNewPermissionsBackend));

  const blink::WebBluetoothDeviceId device_id = RegisterTestCharacteristic();
  FakeBluetoothCharacteristic& test_characteristic =
      battery_device_bundle().characteristic();

  auto [connect_result, max_write_size] = ConnectToDevice(device_id);
  EXPECT_EQ(connect_result, WebBluetoothResult::SUCCESS);

  RecordingWebBluetoothCharacteristicClient notify_client;
  TestFuture<WebBluetoothResult> start_future;
  RemoteCharacteristicStartNotifications(
      test_characteristic.GetIdentifier(),
      notify_client.BindNewEndpointClientAndPassRemote(),
      start_future.GetCallback());
  EXPECT_EQ(start_future.Get(), WebBluetoothResult::SUCCESS);

  TestFuture<void> disconnected_future;
  server_client_.SetDisconnectedCallback(disconnected_future.GetCallback());

  contents()
      ->GetPrimaryMainFrame()
      ->GetStoragePartition()
      ->ClearBluetoothAllowedDevicesMap();

  EXPECT_TRUE(disconnected_future.Wait());
  EXPECT_TRUE(GetAllowedDeviceAddress(device_id).empty());
  EXPECT_FALSE(HasNotifySession(test_characteristic.GetIdentifier()));

  const std::vector<uint8_t> post_clear_value = {4, 5, 6};
  GattCharacteristicValueChanged(adapter_.get(), &test_characteristic,
                                 post_clear_value);
  FlushNotificationDelivery();
  EXPECT_TRUE(notify_client.received_values().empty());
}

}  // namespace content
