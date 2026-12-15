// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/hid/hid_service.h"

#include <cstddef>
#include <memory>
#include <vector>

#include "base/barrier_closure.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "content/browser/hid/hid_test_utils.h"
#include "content/browser/service_worker/embedded_worker_test_helper.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/worker_host/dedicated_worker_host.h"
#include "content/browser/worker_host/dedicated_worker_service_impl.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/hid_delegate.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/test_web_contents_factory.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/test_support/fake_message_dispatch_context.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "services/device/public/cpp/device_features.h"
#include "services/device/public/cpp/test/fake_hid_manager.h"
#include "services/device/public/cpp/test/hid_test_util.h"
#include "services/device/public/cpp/test/test_report_descriptors.h"
#include "services/network/public/cpp/constants.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/hid/hid.mojom.h"

namespace content {

namespace {

using ::base::test::InvokeFuture;
using ::base::test::RunClosure;
using ::base::test::RunOnceClosure;
using ::base::test::TestFuture;
using ::testing::_;
using ::testing::ByMove;
using ::testing::ElementsAre;
using ::testing::Expectation;
using ::testing::Ref;
using ::testing::Return;

enum HidServiceCreationType {
  kCreateUsingRenderFrameHost,
  kCreateUsingDedicatedWorker,
  kCreateUsingServiceWorkerContextCore,
};

const char kTestUrl[] = "https://www.google.com";
const char kTestGuid[] = "test-guid";
const char kCrossOriginTestUrl[] = "https://www.chromium.org";

constexpr uint16_t kVendorGoogle = 0x18d1;
constexpr uint16_t kProductTitan = 0x5026;

std::string HidServiceCreationTypeToString(HidServiceCreationType type) {
  switch (type) {
    case kCreateUsingRenderFrameHost:
      return "CreateUsingRenderFrameHost";
    case kCreateUsingDedicatedWorker:
      return "CreateUsingDedicatedWorker";
    case kCreateUsingServiceWorkerContextCore:
      return "CreateUsingServiceWorkerContextCore";
  }
}

class FakeHidConnectionClient : public device::mojom::HidConnectionClient {
 public:
  FakeHidConnectionClient() = default;
  FakeHidConnectionClient(FakeHidConnectionClient&) = delete;
  FakeHidConnectionClient& operator=(FakeHidConnectionClient&) = delete;
  ~FakeHidConnectionClient() override = default;

  void Bind(
      mojo::PendingReceiver<device::mojom::HidConnectionClient> receiver) {
    receiver_.Bind(std::move(receiver));
  }

  // mojom::HidConnectionClient:
  void OnInputReport(uint8_t report_id,
                     const std::vector<uint8_t>& buffer) override {}

 private:
  mojo::Receiver<device::mojom::HidConnectionClient> receiver_{this};
};

class MockHidManagerClient : public device::mojom::HidManagerClient {
 public:
  MockHidManagerClient() = default;
  MockHidManagerClient(MockHidManagerClient&) = delete;
  MockHidManagerClient& operator=(MockHidManagerClient&) = delete;
  ~MockHidManagerClient() override = default;

  void Bind(mojo::PendingAssociatedReceiver<device::mojom::HidManagerClient>
                receiver) {
    receiver_.Bind(std::move(receiver));
  }

  MOCK_METHOD1(DeviceAdded, void(device::mojom::HidDeviceInfoPtr device_info));
  MOCK_METHOD1(DeviceRemoved,
               void(device::mojom::HidDeviceInfoPtr device_info));
  MOCK_METHOD1(DeviceChanged,
               void(device::mojom::HidDeviceInfoPtr device_info));

 private:
  mojo::AssociatedReceiver<device::mojom::HidManagerClient> receiver_{this};
};

class HidServiceTestHelper {
 public:
  HidServiceTestHelper() {
    ON_CALL(hid_delegate(), GetHidManager).WillByDefault(Return(&hid_manager_));
    ON_CALL(hid_delegate(), IsFidoAllowedForOrigin)
        .WillByDefault(Return(false));
  }
  HidServiceTestHelper(HidServiceTestHelper&) = delete;
  HidServiceTestHelper& operator=(HidServiceTestHelper&) = delete;
  ~HidServiceTestHelper() = default;

  void ConnectDevice(const device::mojom::HidDeviceInfo& device) {
    hid_manager_.AddDevice(device.Clone());
    hid_delegate().OnDeviceAdded(device);
  }

  void DisconnectDevice(const device::mojom::HidDeviceInfo& device) {
    hid_manager_.RemoveDevice(device.guid);
    hid_delegate().OnDeviceRemoved(device);
  }

  // Open a connection to |device|.
  mojo::Remote<device::mojom::HidConnection> OpenDevice(
      const mojo::Remote<blink::mojom::HidService>& hid_service,
      device::mojom::HidDeviceInfoPtr& device,
      FakeHidConnectionClient& connection_client) {
    mojo::PendingRemote<device::mojom::HidConnectionClient>
        hid_connection_client;
    connection_client.Bind(
        hid_connection_client.InitWithNewPipeAndPassReceiver());
    TestFuture<mojo::PendingRemote<device::mojom::HidConnection>>
        pending_remote_future;
    hid_service->Connect(device->guid, std::move(hid_connection_client),
                         pending_remote_future.GetCallback());
    mojo::Remote<device::mojom::HidConnection> connection;
    connection.Bind(pending_remote_future.Take());
    EXPECT_TRUE(connection);
    return connection;
  }

  void UpdateDevice(const device::mojom::HidDeviceInfo& device) {
    hid_manager_.ChangeDevice(device.Clone());
    hid_delegate().OnDeviceChanged(device);
  }

  device::mojom::HidDeviceInfoPtr CreateDeviceWithNoReports() {
    auto collection = device::mojom::HidCollectionInfo::New();
    collection->usage = device::mojom::HidUsageAndPage::New(1, 1);
    auto device_info = device::mojom::HidDeviceInfo::New();
    device_info->guid = kTestGuid;
    device_info->collections.push_back(std::move(collection));
    return device_info;
  }

  device::mojom::HidDeviceInfoPtr CreateDeviceWithOneReport() {
    auto device_info = CreateDeviceWithNoReports();
    auto collection = device::mojom::HidCollectionInfo::New();
    collection->usage = device::mojom::HidUsageAndPage::New(2, 2);
    collection->input_reports.push_back(
        device::mojom::HidReportDescription::New());
    device_info->collections.push_back(std::move(collection));
    return device_info;
  }

  device::mojom::HidDeviceInfoPtr CreateDeviceWithTwoReports() {
    auto device_info = CreateDeviceWithOneReport();
    auto collection = device::mojom::HidCollectionInfo::New();
    collection->usage = device::mojom::HidUsageAndPage::New(3, 3);
    collection->output_reports.push_back(
        device::mojom::HidReportDescription::New());
    device_info->collections.push_back(std::move(collection));
    return device_info;
  }

  device::mojom::HidDeviceInfoPtr CreateFidoDevice() {
    return device::CreateDeviceFromReportDescriptor(
        /*vendor_id=*/0x1234, /*product_id=*/0xabcd,
        device::TestReportDescriptors::FidoU2fHid());
  }

  device::mojom::HidDeviceInfoPtr CreateNestedFidoDevice() {
    return device::CreateDeviceFromReportDescriptor(
        /*vendor_id=*/0x1234, /*product_id=*/0xabcd,
        device::TestReportDescriptors::VendorWithNestedFido());
  }

  device::mojom::HidDeviceInfoPtr CreateNestedKeyboardDevice() {
    return device::CreateDeviceFromReportDescriptor(
        /*vendor_id=*/0x1234, /*product_id=*/0xabcd,
        device::TestReportDescriptors::VendorWithNestedKeyboard());
  }

  device::mojom::HidDeviceInfoPtr CreateBootMouseDevice() {
    return device::CreateDeviceFromReportDescriptor(
        /*vendor_id=*/0x1234, /*product_id=*/0xabcd,
        device::TestReportDescriptors::Mouse());
  }

  device::mojom::HidDeviceInfoPtr CreateTitanFidoDevice() {
    return device::CreateDeviceFromReportDescriptor(
        kVendorGoogle, kProductTitan,
        device::TestReportDescriptors::FidoU2fHid());
  }

  device::mojom::HidDeviceInfoPtr CreateTitanSiblingDevice() {
    return device::CreateDeviceFromReportDescriptor(
        kVendorGoogle, kProductTitan,
        device::TestReportDescriptors::VendorDefinedInputOutput());
  }

  void FlushHidServicePipe(
      const mojo::Remote<blink::mojom::HidService>& hid_service) {
    // Run GetDevices to flush mojo request.
    TestFuture<std::vector<device::mojom::HidDeviceInfoPtr>> devices_future;
    hid_service->GetDevices(devices_future.GetCallback());
    EXPECT_TRUE(devices_future.Wait());
  }

  MockHidDelegate& hid_delegate() { return test_client_.delegate(); }
  FakeHidConnectionClient* connection_client() { return &connection_client_; }
  device::FakeHidManager& hid_manager() { return hid_manager_; }

 private:
  HidTestContentBrowserClient test_client_;
  raw_ptr<ContentBrowserClient> original_client_ = nullptr;
  device::FakeHidManager hid_manager_;
  FakeHidConnectionClient connection_client_;
  ScopedContentBrowserClientSetting setting{&test_client_};
};

class HidServiceBaseTest : public testing::Test, public HidServiceTestHelper {
 public:
  HidServiceBaseTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {
            blink::features::kWebHID,
#if BUILDFLAG(IS_ANDROID)
            features::kWebHidOnDesktopAndroidServiceWorkers,
#endif  // BUILDFLAG(IS_ANDROID)
        },
        /*disabled_features=*/{});
  }
  HidServiceBaseTest(HidServiceBaseTest&) = delete;
  HidServiceBaseTest& operator=(HidServiceBaseTest&) = delete;
  ~HidServiceBaseTest() override = default;

  mojo::Remote<blink::mojom::HidService>& GetService(
      HidServiceCreationType type) {
    switch (type) {
      case kCreateUsingRenderFrameHost:
        web_contents_ =
            web_contents_factory_.CreateWebContents(&browser_context_);
        static_cast<TestWebContents*>(web_contents_)
            ->NavigateAndCommit(GURL(kTestUrl));
        static_cast<TestWebContents*>(web_contents_)
            ->GetPrimaryMainFrame()
            ->GetHidService(service_.BindNewPipeAndPassReceiver());
        break;
      case kCreateUsingDedicatedWorker: {
        web_contents_ =
            web_contents_factory_.CreateWebContents(&browser_context_);
        static_cast<TestWebContents*>(web_contents_)
            ->NavigateAndCommit(GURL(kTestUrl));
        auto* rfh =
            static_cast<TestWebContents*>(web_contents_)->GetPrimaryMainFrame();
        dedicated_worker_host_ = std::make_unique<DedicatedWorkerHost>(
            &dedicated_worker_service_, blink::DedicatedWorkerToken(),
            rfh->GetProcess(), rfh->GetGlobalId(), rfh->GetWeakDocumentPtr(),
            rfh->GetStorageKey().origin(), rfh->GetStorageKey(),
            rfh->GetStorageKey().origin(),
            rfh->GetIsolationInfoForSubresources(),
            rfh->BuildClientSecurityState(),
            rfh->policy_container_host()->policies(),
            /*creator_coep_reporter=*/nullptr,
            network::GetTestNetworkRestrictionsId(),
            mojo::PendingReceiver<blink::mojom::DedicatedWorkerHost>(),
            net::StorageAccessApiStatus::kNone, rfh->GetPermissionsPolicy(),
            /*allow_parameter=*/network::ParsedPermissionsPolicy());
        dedicated_worker_host_->BindHidService(
            service_.BindNewPipeAndPassReceiver());
        break;
      }
      case kCreateUsingServiceWorkerContextCore: {
        auto scope = GURL(kTestUrl);
        auto origin = url::Origin::Create(scope);
        auto worker_url = scope.Resolve("worker.js");
        embedded_worker_test_helper_ =
            std::make_unique<EmbeddedWorkerTestHelper>(base::FilePath());
        EmbeddedWorkerTestHelper::RegistrationAndVersionPair pair =
            embedded_worker_test_helper_->PrepareRegistrationAndVersion(
                scope, worker_url);
        worker_version_ = pair.second;
        worker_version_->set_fetch_handler_type(
            ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
        // Since this test fixture is used expecting device events being
        // handled, simulate the script having hid event handlers by setting
        // `has_hid_event_handlers_` of `worker_version_` before it is being
        // activated.
        worker_version_->set_has_hid_event_handlers(true);
        worker_version_->SetStatus(ServiceWorkerVersion::Status::ACTIVATED);
        pair.first->SetActiveVersion(worker_version_);
        auto* embedded_worker = worker_version_->embedded_worker();
        embedded_worker_test_helper_->StartWorker(
            embedded_worker,
            embedded_worker_test_helper_->CreateStartParams(pair.second));
        EXPECT_CALL(hid_delegate(), IsServiceWorkerAllowedForOrigin(origin))
            .WillOnce(Return(true));
        embedded_worker->BindHidService(origin,
                                        service_.BindNewPipeAndPassReceiver());
        break;
      }
    }
    RegisterHidManagerClient(service_);
    return service_;
  }

  BrowserContext* GetBrowserContext(HidServiceCreationType type) {
    switch (type) {
      case kCreateUsingRenderFrameHost:
      case kCreateUsingDedicatedWorker:
        return &browser_context_;
      case kCreateUsingServiceWorkerContextCore:
        if (embedded_worker_test_helper_->context()) {
          return embedded_worker_test_helper_->context()
              ->wrapper()
              ->browser_context();
        }
        break;
    }
    NOTREACHED();
  }

  void CheckHidServiceConnectedState(HidServiceCreationType type,
                                     bool expected_state) {
    if (type == kCreateUsingRenderFrameHost ||
        type == kCreateUsingDedicatedWorker) {
      ASSERT_EQ(
          web_contents_->IsCapabilityActive(WebContentsCapabilityType::kHID),
          expected_state);
    } else if (type == kCreateUsingServiceWorkerContextCore) {
      ASSERT_EQ(worker_version_->GetExternalRequestCountForTest(),
                expected_state ? 1u : 0u);
    }
  }

  MockHidManagerClient& hid_manager_client() { return hid_manager_client_; }

  void RegisterHidManagerClient(
      const mojo::Remote<blink::mojom::HidService>& service) {
    mojo::PendingAssociatedRemote<device::mojom::HidManagerClient>
        hid_manager_client;
    hid_manager_client_.Bind(
        hid_manager_client.InitWithNewEndpointAndPassReceiver());
    service->RegisterClient(std::move(hid_manager_client));
    FlushHidServicePipe(service);
  }

 protected:
  BrowserTaskEnvironment task_environment_;
  mojo::Remote<blink::mojom::HidService> service_;

  // For create hid service using RenderFrameHost.
  TestBrowserContext browser_context_;
  TestWebContentsFactory web_contents_factory_;
  raw_ptr<WebContents> web_contents_;  // Owned by |web_contents_factory_|.
  MockHidManagerClient hid_manager_client_;

  // For create hid service using dedicated worker.
  DedicatedWorkerServiceImpl dedicated_worker_service_;
  std::unique_ptr<DedicatedWorkerHost> dedicated_worker_host_;

  // For create hid service using service worker.
  std::unique_ptr<EmbeddedWorkerTestHelper> embedded_worker_test_helper_;
  scoped_refptr<content::ServiceWorkerVersion> worker_version_;
  base::test::ScopedFeatureList feature_list_;
};

class HidServiceRenderFrameHostTest : public RenderViewHostImplTestHarness,
                                      public HidServiceTestHelper {
 public:
  HidServiceRenderFrameHostTest() {
    scoped_feature_list_.InitAndEnableFeature(blink::features::kWebHID);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class HidServiceTest
    : public HidServiceBaseTest,
      public testing::WithParamInterface<HidServiceCreationType> {};

// Test fixture parameterized for fido allowed or not.
class HidServiceFidoTest : public HidServiceBaseTest,
                           public testing::WithParamInterface<
                               std::tuple<HidServiceCreationType, bool>> {
 public:
  void SetUp() override {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {
            features::kWebHidRecursiveFiltering,
            features::kSecurityKeyHidInterfacesAreFido,
        },
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Test fixture for service worker specific tests.
class HidServiceServiceWorkerBrowserContextDestroyedTest
    : public HidServiceBaseTest {
 public:
  void DestroyBrowserContext() {
    // Reset |embedded_worker_test_helper_| will subsequently destroy the
    // BrowserContext associated with it.
    embedded_worker_test_helper_.reset();
  }

  void SetUp() override { GetService(kCreateUsingServiceWorkerContextCore); }
};

}  // namespace

TEST_P(HidServiceTest, GetDevicesWithPermission) {
  const auto& service = GetService(GetParam());

  auto collection = device::mojom::HidCollectionInfo::New();
  collection->usage = device::mojom::HidUsageAndPage::New(0xff00, 0x0001);
  collection->input_reports.push_back(
      device::mojom::HidReportDescription::New());
  auto device_info = device::mojom::HidDeviceInfo::New();
  device_info->guid = kTestGuid;
  device_info->collections.push_back(std::move(collection));
  ConnectDevice(*device_info);

  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));

  base::RunLoop run_loop;
  std::vector<device::mojom::HidDeviceInfoPtr> devices;
  service->GetDevices(base::BindLambdaForTesting(
      [&run_loop, &devices](std::vector<device::mojom::HidDeviceInfoPtr> d) {
        devices = std::move(d);
        run_loop.Quit();
      }));
  run_loop.Run();
  EXPECT_EQ(1u, devices.size());
}

TEST_P(HidServiceTest, GetDevicesWithoutPermission) {
  const auto& service = GetService(GetParam());

  auto device_info = CreateDeviceWithOneReport();
  ConnectDevice(*device_info);

  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(false));

  base::RunLoop run_loop;
  std::vector<device::mojom::HidDeviceInfoPtr> devices;
  service->GetDevices(base::BindLambdaForTesting(
      [&run_loop, &devices](std::vector<device::mojom::HidDeviceInfoPtr> d) {
        devices = std::move(d);
        run_loop.Quit();
      }));
  run_loop.Run();
  EXPECT_EQ(0u, devices.size());
}

TEST_P(HidServiceTest, RequestDevice) {
  auto service_creation_type = GetParam();
  const auto& service = GetService(service_creation_type);

  auto device_info = CreateDeviceWithOneReport();
  std::vector<device::mojom::HidDeviceInfoPtr> device_infos;
  device_infos.push_back(device_info.Clone());
  ConnectDevice(*device_info);

  if (service_creation_type == kCreateUsingRenderFrameHost) {
    static_cast<TestWebContents*>(web_contents_)
        ->GetPrimaryMainFrame()
        ->SimulateUserActivation();
    EXPECT_CALL(hid_delegate(), CanRequestDevicePermission)
        .WillOnce(Return(true));
    EXPECT_CALL(hid_delegate(), RunChooserInternal)
        .WillOnce(Return(ByMove(std::move(device_infos))));
  }

  base::RunLoop run_loop;
  std::vector<device::mojom::HidDeviceInfoPtr> chosen_devices;
  service->RequestDevice(
      std::vector<blink::mojom::HidDeviceFilterPtr>(),
      std::vector<blink::mojom::HidDeviceFilterPtr>(),
      base::BindLambdaForTesting(
          [&run_loop,
           &chosen_devices](std::vector<device::mojom::HidDeviceInfoPtr> d) {
            chosen_devices = std::move(d);
            run_loop.Quit();
          }));
  run_loop.Run();
  if (service_creation_type == kCreateUsingRenderFrameHost) {
    EXPECT_EQ(1u, chosen_devices.size());
  } else {
    EXPECT_EQ(0u, chosen_devices.size());
  }
}

TEST_P(HidServiceTest, RequestDeviceWithoutUserActivation) {
  const auto& service = GetService(GetParam());

  ON_CALL(hid_delegate(), CanRequestDevicePermission)
      .WillByDefault(Return(true));
  EXPECT_CALL(hid_delegate(), RunChooserInternal).Times(0);

  base::RunLoop run_loop;
  std::vector<device::mojom::HidDeviceInfoPtr> chosen_devices;
  service->RequestDevice(
      std::vector<blink::mojom::HidDeviceFilterPtr>(),
      std::vector<blink::mojom::HidDeviceFilterPtr>(),
      base::BindLambdaForTesting(
          [&run_loop,
           &chosen_devices](std::vector<device::mojom::HidDeviceInfoPtr> d) {
            chosen_devices = std::move(d);
            run_loop.Quit();
          }));
  run_loop.Run();
  EXPECT_EQ(0u, chosen_devices.size());
}

TEST_P(HidServiceTest, RequestDeviceWhenInactive) {
  if (GetParam() != kCreateUsingRenderFrameHost) {
    return;
  }
  const auto& service = GetService(GetParam());

  auto* rfh =
      static_cast<TestWebContents*>(web_contents_)->GetPrimaryMainFrame();
  rfh->SimulateUserActivation();

  static_cast<RenderFrameHostImpl*>(rfh)->SetLifecycleState(
      RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(rfh->IsActive());

  ON_CALL(hid_delegate(), CanRequestDevicePermission)
      .WillByDefault(Return(true));
  EXPECT_CALL(hid_delegate(), RunChooserInternal).Times(0);

  TestFuture<std::vector<device::mojom::HidDeviceInfoPtr>> future;
  service->RequestDevice(std::vector<blink::mojom::HidDeviceFilterPtr>(),
                         std::vector<blink::mojom::HidDeviceFilterPtr>(),
                         future.GetCallback());
  EXPECT_EQ(0u, future.Get().size());
}

// Verifies that an inactive document cannot open a connection to a device it
// already has permission for.
TEST_P(HidServiceTest, ConnectWhenInactive) {
  if (GetParam() != kCreateUsingRenderFrameHost) {
    return;
  }
  const auto& service = GetService(GetParam());

  auto device_info = CreateDeviceWithOneReport();
  ConnectDevice(*device_info);

  auto* rfh =
      static_cast<TestWebContents*>(web_contents_)->GetPrimaryMainFrame();
  static_cast<RenderFrameHostImpl*>(rfh)->SetLifecycleState(
      RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(rfh->IsActive());

  ON_CALL(hid_delegate(), GetDeviceInfo)
      .WillByDefault(Return(device_info.get()));
  ON_CALL(hid_delegate(), HasDevicePermission).WillByDefault(Return(true));
  EXPECT_CALL(hid_delegate(), IncrementConnectionCount).Times(0);

  mojo::PendingRemote<device::mojom::HidConnectionClient> hid_connection_client;
  connection_client()->Bind(
      hid_connection_client.InitWithNewPipeAndPassReceiver());
  TestFuture<mojo::PendingRemote<device::mojom::HidConnection>> future;
  service->Connect(kTestGuid, std::move(hid_connection_client),
                   future.GetCallback());
  EXPECT_FALSE(future.Take());
  CheckHidServiceConnectedState(GetParam(), false);
}

// Verifies that if a document becomes inactive while Connect() is in flight,
// FinishConnect() drops the connection and decrements the active frame count.
TEST_P(HidServiceTest, ConnectBecomesInactiveBeforeCompletion) {
  if (GetParam() != kCreateUsingRenderFrameHost) {
    return;
  }
  const auto& service = GetService(GetParam());

  auto device_info = CreateDeviceWithOneReport();
  ConnectDevice(*device_info);

  auto* rfh = static_cast<RenderFrameHostImpl*>(
      static_cast<TestWebContents*>(web_contents_)->GetPrimaryMainFrame());
  ON_CALL(hid_delegate(), GetDeviceInfo)
      .WillByDefault(Return(device_info.get()));
  ON_CALL(hid_delegate(), HasDevicePermission).WillByDefault(Return(true));
  EXPECT_CALL(hid_delegate(), IncrementConnectionCount).WillOnce([&]() {
    rfh->SetLifecycleState(
        RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  });
  TestFuture<void> decrement_future;
  EXPECT_CALL(hid_delegate(), DecrementConnectionCount).WillOnce([&]() {
    decrement_future.SetValue();
  });

  mojo::PendingRemote<device::mojom::HidConnectionClient> hid_connection_client;
  connection_client()->Bind(
      hid_connection_client.InitWithNewPipeAndPassReceiver());
  TestFuture<mojo::PendingRemote<device::mojom::HidConnection>> future;
  service->Connect(kTestGuid, std::move(hid_connection_client),
                   future.GetCallback());
  EXPECT_FALSE(future.Take());
  EXPECT_TRUE(decrement_future.Wait());
  CheckHidServiceConnectedState(GetParam(), false);
}

// Verifies that an inactive document cannot revoke the origin's permission.
TEST_P(HidServiceTest, ForgetWhenInactive) {
  if (GetParam() != kCreateUsingRenderFrameHost) {
    return;
  }
  const auto& service = GetService(GetParam());

  auto* rfh =
      static_cast<TestWebContents*>(web_contents_)->GetPrimaryMainFrame();
  static_cast<RenderFrameHostImpl*>(rfh)->SetLifecycleState(
      RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  EXPECT_FALSE(rfh->IsActive());

  EXPECT_CALL(hid_delegate(), RevokeDevicePermission).Times(0);

  TestFuture<bool> future;
  service->Forget(CreateDeviceWithOneReport(), future.GetCallback());
  EXPECT_FALSE(future.Get());
}

TEST_P(HidServiceTest, OpenAndCloseHidConnection) {
  auto service_creation_type = GetParam();
  const auto& service = GetService(service_creation_type);

  auto device_info = CreateDeviceWithOneReport();
  ConnectDevice(*device_info);

  mojo::PendingRemote<device::mojom::HidConnectionClient> hid_connection_client;
  connection_client()->Bind(
      hid_connection_client.InitWithNewPipeAndPassReceiver());

  CheckHidServiceConnectedState(service_creation_type, false);

  base::RunLoop run_loop;
  mojo::Remote<device::mojom::HidConnection> connection;
  EXPECT_CALL(hid_delegate(), GetDeviceInfo)
      .WillOnce(Return(device_info.get()));
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  EXPECT_CALL(hid_delegate(),
              IncrementConnectionCount(GetBrowserContext(service_creation_type),
                                       url::Origin::Create(GURL(kTestUrl))));
  service->Connect(
      kTestGuid, std::move(hid_connection_client),
      base::BindLambdaForTesting(
          [&run_loop,
           &connection](mojo::PendingRemote<device::mojom::HidConnection> c) {
            connection.Bind(std::move(c));
            run_loop.Quit();
          }));
  run_loop.Run();
  EXPECT_TRUE(connection.is_connected());

  CheckHidServiceConnectedState(service_creation_type, true);

  base::RunLoop disconnect_run_loop;
  // Destroying |connection| will also disconnect the watcher.
  EXPECT_CALL(hid_delegate(),
              DecrementConnectionCount(GetBrowserContext(service_creation_type),
                                       url::Origin::Create(GURL(kTestUrl))))
      .WillOnce(RunClosure(disconnect_run_loop.QuitClosure()));
  connection.reset();

  disconnect_run_loop.Run();
  CheckHidServiceConnectedState(service_creation_type, false);
}

TEST_P(HidServiceTest, OpenHidConnectionFail) {
  auto service_creation_type = GetParam();
  const auto& service = GetService(service_creation_type);

  // Note here no device is connected to the HID manager so opening connection
  // will fail.
  auto device_info = CreateDeviceWithOneReport();

  mojo::PendingRemote<device::mojom::HidConnectionClient> hid_connection_client;
  connection_client()->Bind(
      hid_connection_client.InitWithNewPipeAndPassReceiver());

  CheckHidServiceConnectedState(service_creation_type, false);

  base::RunLoop run_loop;
  mojo::Remote<device::mojom::HidConnection> connection;
  TestFuture<mojo::PendingRemote<device::mojom::HidConnection>>
      pending_remote_future;
  EXPECT_CALL(hid_delegate(), GetDeviceInfo)
      .WillOnce(Return(device_info.get()));
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  EXPECT_CALL(hid_delegate(),
              IncrementConnectionCount(GetBrowserContext(service_creation_type),
                                       url::Origin::Create(GURL(kTestUrl))));
  EXPECT_CALL(hid_delegate(),
              DecrementConnectionCount(GetBrowserContext(service_creation_type),
                                       url::Origin::Create(GURL(kTestUrl))))
      .WillOnce(RunClosure(run_loop.QuitClosure()));
  service->Connect(kTestGuid, std::move(hid_connection_client),
                   pending_remote_future.GetCallback());
  EXPECT_FALSE(pending_remote_future.Take());

  run_loop.Run();
  CheckHidServiceConnectedState(service_creation_type, false);
}

TEST_F(HidServiceRenderFrameHostTest, OpenAndNavigateCrossOrigin) {
  // The test assumes the previous page gets deleted after navigation,
  // disconnecting the device. Disable back/forward cache to ensure that it
  // doesn't get preserved in the cache.
  // TODO(crbug.com/40232335): Integrate WebHID with bfcache and remove this.
  DisableBackForwardCacheForTesting(web_contents(),
                                    BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL(kTestUrl));

  mojo::Remote<blink::mojom::HidService> service;
  contents()->GetPrimaryMainFrame()->GetHidService(
      service.BindNewPipeAndPassReceiver());

  auto device_info = CreateDeviceWithOneReport();
  ConnectDevice(*device_info);

  mojo::PendingRemote<device::mojom::HidConnectionClient> hid_connection_client;
  connection_client()->Bind(
      hid_connection_client.InitWithNewPipeAndPassReceiver());

  EXPECT_FALSE(contents()->IsCapabilityActive(WebContentsCapabilityType::kHID));

  base::RunLoop run_loop;
  mojo::Remote<device::mojom::HidConnection> connection;
  EXPECT_CALL(hid_delegate(), GetDeviceInfo)
      .WillOnce(Return(device_info.get()));
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  EXPECT_CALL(hid_delegate(),
              IncrementConnectionCount(browser_context(),
                                       url::Origin::Create(GURL(kTestUrl))));
  service->Connect(
      kTestGuid, std::move(hid_connection_client),
      base::BindLambdaForTesting(
          [&run_loop,
           &connection](mojo::PendingRemote<device::mojom::HidConnection> c) {
            connection.Bind(std::move(c));
            run_loop.Quit();
          }));
  run_loop.Run();
  EXPECT_TRUE(connection.is_connected());

  EXPECT_TRUE(contents()->IsCapabilityActive(WebContentsCapabilityType::kHID));

  EXPECT_CALL(hid_delegate(),
              DecrementConnectionCount(browser_context(),
                                       url::Origin::Create(GURL(kTestUrl))));
  NavigateAndCommit(GURL(kCrossOriginTestUrl));

  base::RunLoop disconnect_loop;
  connection.set_disconnect_handler(disconnect_loop.QuitClosure());

  disconnect_loop.Run();
  EXPECT_FALSE(contents()->IsCapabilityActive(WebContentsCapabilityType::kHID));
  EXPECT_FALSE(connection.is_connected());
}

TEST_P(HidServiceTest, RegisterClient) {
  GetService(GetParam());

  // 1. Connect a device and wait for DeviceAdded.
  auto device_info = CreateDeviceWithOneReport();
  base::RunLoop device_added_loop;
  EXPECT_CALL(hid_manager_client(), DeviceAdded(_))
      .WillOnce(RunClosure(device_added_loop.QuitClosure()));
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  ConnectDevice(*device_info);
  device_added_loop.Run();

  // 2. Disconnect the device and wait for DeviceRemoved.
  base::RunLoop device_removed_loop;
  EXPECT_CALL(hid_manager_client(), DeviceRemoved(_))
      .WillOnce(RunClosure(device_removed_loop.QuitClosure()));
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  DisconnectDevice(*device_info);
  device_removed_loop.Run();
}

TEST_P(HidServiceTest, RevokeDevicePermission) {
  auto service_creation_type = GetParam();
  const auto& service = GetService(service_creation_type);

  // For now the device has permission.
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));

  // Create a new device.
  auto device_info = device::mojom::HidDeviceInfo::New();
  device_info->guid = kTestGuid;
  ConnectDevice(*device_info);

  // Connect the device.
  mojo::PendingRemote<device::mojom::HidConnectionClient> hid_connection_client;
  connection_client()->Bind(
      hid_connection_client.InitWithNewPipeAndPassReceiver());

  CheckHidServiceConnectedState(service_creation_type, false);

  base::RunLoop run_loop;
  mojo::Remote<device::mojom::HidConnection> connection;
  EXPECT_CALL(hid_delegate(), GetDeviceInfo)
      .WillOnce(Return(device_info.get()));
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  EXPECT_CALL(hid_delegate(),
              IncrementConnectionCount(GetBrowserContext(service_creation_type),
                                       url::Origin::Create(GURL(kTestUrl))));
  service->Connect(
      kTestGuid, std::move(hid_connection_client),
      base::BindLambdaForTesting(
          [&run_loop,
           &connection](mojo::PendingRemote<device::mojom::HidConnection> c) {
            connection.Bind(std::move(c));
            run_loop.Quit();
          }));
  run_loop.Run();
  testing::Mock::VerifyAndClearExpectations(&hid_delegate());

  CheckHidServiceConnectedState(service_creation_type, true);
  EXPECT_TRUE(connection.is_connected());

  base::RunLoop disconnect_loop;
  connection.set_disconnect_handler(disconnect_loop.QuitClosure());

  // Simulate user revoking permission.
  url::Origin origin = url::Origin::Create(GURL(kTestUrl));
  EXPECT_CALL(hid_delegate(),
              DecrementConnectionCount(GetBrowserContext(service_creation_type),
                                       url::Origin::Create(GURL(kTestUrl))));
  EXPECT_CALL(hid_delegate(), GetDeviceInfo)
      .WillOnce(Return(device_info.get()));
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(false));
  hid_delegate().OnPermissionRevoked(origin);
  testing::Mock::VerifyAndClearExpectations(&hid_delegate());

  disconnect_loop.Run();
  CheckHidServiceConnectedState(service_creation_type, false);
  EXPECT_FALSE(connection.is_connected());
}

TEST_P(HidServiceTest, RevokeDevicePermissionWithoutConnection) {
  auto service_creation_type = GetParam();
  GetService(service_creation_type);

  // Simulate user revoking permission.
  url::Origin origin = url::Origin::Create(GURL(kTestUrl));
  hid_delegate().OnPermissionRevoked(origin);

  base::RunLoop().RunUntilIdle();
  CheckHidServiceConnectedState(service_creation_type, false);
}

TEST_P(HidServiceTest, DeviceRemovedDisconnect) {
  auto service_creation_type = GetParam();
  const auto& service = GetService(service_creation_type);

  // For now the device has permission.
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));

  // Create a new device.
  auto device_info = device::mojom::HidDeviceInfo::New();
  device_info->guid = kTestGuid;
  ConnectDevice(*device_info);

  // Connect the device.
  mojo::PendingRemote<device::mojom::HidConnectionClient> hid_connection_client;
  connection_client()->Bind(
      hid_connection_client.InitWithNewPipeAndPassReceiver());

  CheckHidServiceConnectedState(service_creation_type, false);

  base::RunLoop run_loop;
  mojo::Remote<device::mojom::HidConnection> connection;
  EXPECT_CALL(hid_delegate(), GetDeviceInfo)
      .WillOnce(Return(device_info.get()));
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  EXPECT_CALL(hid_delegate(),
              IncrementConnectionCount(GetBrowserContext(service_creation_type),
                                       url::Origin::Create(GURL(kTestUrl))));
  service->Connect(
      kTestGuid, std::move(hid_connection_client),
      base::BindLambdaForTesting(
          [&run_loop,
           &connection](mojo::PendingRemote<device::mojom::HidConnection> c) {
            connection.Bind(std::move(c));
            run_loop.Quit();
          }));
  run_loop.Run();

  CheckHidServiceConnectedState(service_creation_type, true);
  EXPECT_TRUE(connection.is_connected());

  base::RunLoop disconnect_loop;
  connection.set_disconnect_handler(disconnect_loop.QuitClosure());

  // Disconnect the device.
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  EXPECT_CALL(hid_delegate(),
              DecrementConnectionCount(GetBrowserContext(service_creation_type),
                                       url::Origin::Create(GURL(kTestUrl))));
  DisconnectDevice(*device_info);

  disconnect_loop.Run();
  CheckHidServiceConnectedState(service_creation_type, false);
  EXPECT_FALSE(connection.is_connected());
}

TEST_P(HidServiceTest, DeviceChangedDoesNotDisconnect) {
  auto service_creation_type = GetParam();
  const auto& service = GetService(service_creation_type);

  // Create a new device.
  base::RunLoop device_added_loop;
  EXPECT_CALL(hid_manager_client(), DeviceAdded)
      .WillOnce(RunClosure(device_added_loop.QuitClosure()));
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  auto device_info = CreateDeviceWithOneReport();
  ConnectDevice(*device_info);
  device_added_loop.Run();

  // Connect the device.
  mojo::PendingRemote<device::mojom::HidConnectionClient> hid_connection_client;
  connection_client()->Bind(
      hid_connection_client.InitWithNewPipeAndPassReceiver());

  CheckHidServiceConnectedState(service_creation_type, false);

  base::RunLoop run_loop;
  mojo::Remote<device::mojom::HidConnection> connection;
  EXPECT_CALL(hid_delegate(), GetDeviceInfo)
      .WillOnce(Return(device_info.get()));
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  EXPECT_CALL(hid_delegate(),
              IncrementConnectionCount(GetBrowserContext(service_creation_type),
                                       url::Origin::Create(GURL(kTestUrl))));
  service->Connect(
      kTestGuid, std::move(hid_connection_client),
      base::BindLambdaForTesting(
          [&](mojo::PendingRemote<device::mojom::HidConnection> c) {
            connection.Bind(std::move(c));
            run_loop.Quit();
          }));
  run_loop.Run();

  CheckHidServiceConnectedState(service_creation_type, true);
  EXPECT_TRUE(connection.is_connected());

  // Update the device info. Permissions are not affected.
  auto updated_device_info = CreateDeviceWithTwoReports();
  EXPECT_CALL(hid_delegate(), GetDeviceInfo)
      .WillOnce(Return(updated_device_info.get()));
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  UpdateDevice(*updated_device_info);

  // Make sure the device is still connected.
  CheckHidServiceConnectedState(service_creation_type, true);
  EXPECT_TRUE(connection.is_connected());

  base::RunLoop disconnect_loop;
  connection.set_disconnect_handler(disconnect_loop.QuitClosure());

  // Simulate user revoking permission.
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(false));
  url::Origin origin = url::Origin::Create(GURL(kTestUrl));
  EXPECT_CALL(hid_delegate(),
              DecrementConnectionCount(GetBrowserContext(service_creation_type),
                                       url::Origin::Create(GURL(kTestUrl))));
  hid_delegate().OnPermissionRevoked(origin);

  disconnect_loop.Run();
  CheckHidServiceConnectedState(service_creation_type, false);
  EXPECT_FALSE(connection.is_connected());
}

TEST_P(HidServiceTest, UnblockedDeviceChangedToBlockedDisconnects) {
  auto service_creation_type = GetParam();
  const auto& service = GetService(service_creation_type);

  // Create a new device. For now, the device has permission.
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  base::RunLoop device_added_loop;
  EXPECT_CALL(hid_manager_client(), DeviceAdded)
      .WillOnce(RunClosure(device_added_loop.QuitClosure()));
  auto device_info = CreateDeviceWithOneReport();
  ConnectDevice(*device_info);
  device_added_loop.Run();

  // Connect the device.
  mojo::PendingRemote<device::mojom::HidConnectionClient> hid_connection_client;
  connection_client()->Bind(
      hid_connection_client.InitWithNewPipeAndPassReceiver());

  CheckHidServiceConnectedState(service_creation_type, false);

  base::RunLoop connect_loop;
  mojo::Remote<device::mojom::HidConnection> connection;
  EXPECT_CALL(hid_delegate(), GetDeviceInfo)
      .WillOnce(Return(device_info.get()));
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  EXPECT_CALL(hid_delegate(),
              IncrementConnectionCount(GetBrowserContext(service_creation_type),
                                       url::Origin::Create(GURL(kTestUrl))));
  service->Connect(
      kTestGuid, std::move(hid_connection_client),
      base::BindLambdaForTesting(
          [&](mojo::PendingRemote<device::mojom::HidConnection> c) {
            connection.Bind(std::move(c));
            connect_loop.Quit();
          }));
  connect_loop.Run();

  CheckHidServiceConnectedState(service_creation_type, true);
  EXPECT_TRUE(connection.is_connected());

  // Update the device info. With the update, the device loses permission and
  // the connection is closed.
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(false));
  EXPECT_CALL(hid_manager_client(), DeviceRemoved).Times(0);
  EXPECT_CALL(hid_manager_client(), DeviceChanged).Times(0);
  auto updated_device_info = device::mojom::HidDeviceInfo::New();
  updated_device_info->guid = kTestGuid;
  base::RunLoop disconnect_loop;
  connection.set_disconnect_handler(disconnect_loop.QuitClosure());
  EXPECT_CALL(hid_delegate(),
              DecrementConnectionCount(GetBrowserContext(service_creation_type),
                                       url::Origin::Create(GURL(kTestUrl))));
  UpdateDevice(*updated_device_info);
  disconnect_loop.Run();

  CheckHidServiceConnectedState(service_creation_type, false);
  EXPECT_FALSE(connection.is_connected());
}

TEST_P(HidServiceTest, BlockedDeviceChangedToUnblockedDispatchesDeviceChanged) {
  GetService(GetParam());

  // Create a new device. The device is blocked because it has no reports.
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  EXPECT_CALL(hid_manager_client(), DeviceAdded).Times(0);
  auto device_info = CreateDeviceWithNoReports();
  ConnectDevice(*device_info);

  // Update the device. After the update, the device has an input report and is
  // no longer blocked. The DeviceChanged event should be dispatched to the
  // client.
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  base::RunLoop device_changed_loop;
  EXPECT_CALL(hid_manager_client(), DeviceChanged)
      .WillOnce(RunClosure(device_changed_loop.QuitClosure()));
  auto updated_device_info = CreateDeviceWithOneReport();
  UpdateDevice(*updated_device_info);
  device_changed_loop.Run();

  // Disconnect the device. DeviceRemoved should be dispatched to the client.
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  base::RunLoop device_removed_loop;
  EXPECT_CALL(hid_manager_client(), DeviceRemoved)
      .WillOnce(RunClosure(device_removed_loop.QuitClosure()));
  DisconnectDevice(*updated_device_info);
  device_removed_loop.Run();
}

TEST_P(HidServiceTest, Forget) {
  auto service_creation_type = GetParam();
  const auto& service = GetService(service_creation_type);

  // For now the device has permission.
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillRepeatedly(Return(true));

  // Create a new device.
  auto device_info = device::mojom::HidDeviceInfo::New();
  device_info->guid = kTestGuid;
  ConnectDevice(*device_info);
  EXPECT_CALL(hid_delegate(), GetDeviceInfo)
      .WillRepeatedly(Return(device_info.get()));

  // Connect the device.
  mojo::PendingRemote<device::mojom::HidConnectionClient> hid_connection_client;
  connection_client()->Bind(
      hid_connection_client.InitWithNewPipeAndPassReceiver());

  CheckHidServiceConnectedState(service_creation_type, false);

  TestFuture<mojo::PendingRemote<device::mojom::HidConnection>>
      future_connection;
  EXPECT_CALL(hid_delegate(),
              IncrementConnectionCount(GetBrowserContext(service_creation_type),
                                       url::Origin::Create(GURL(kTestUrl))));
  service->Connect(kTestGuid, std::move(hid_connection_client),
                   future_connection.GetCallback());
  mojo::Remote<device::mojom::HidConnection> connection(
      future_connection.Take());

  CheckHidServiceConnectedState(service_creation_type, true);
  EXPECT_TRUE(connection.is_connected());

  base::RunLoop disconnect_loop;
  connection.set_disconnect_handler(disconnect_loop.QuitClosure());

  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(false));
  EXPECT_CALL(hid_delegate(), RevokeDevicePermission)
      .WillOnce([this](BrowserContext* browser_context,
                       RenderFrameHost* render_frame_host,
                       const url::Origin& origin,
                       const device::mojom::HidDeviceInfo& device) {
        hid_delegate().OnPermissionRevoked(origin);
      });
  base::MockCallback<blink::mojom::HidService::ForgetCallback> forget_callback;
  EXPECT_CALL(forget_callback, Run(true));
  EXPECT_CALL(hid_delegate(),
              DecrementConnectionCount(GetBrowserContext(service_creation_type),
                                       url::Origin::Create(GURL(kTestUrl))));
  service->Forget(std::move(device_info), forget_callback.Get());

  disconnect_loop.Run();
  CheckHidServiceConnectedState(service_creation_type, false);
  EXPECT_FALSE(connection.is_connected());
}

TEST_P(HidServiceTest, OpenDevicesThenRemoveDevices) {
  auto service_creation_type = GetParam();
  const auto& service = GetService(service_creation_type);

  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillRepeatedly(Return(true));

  size_t num_devices = 5;
  std::vector<device::mojom::HidDeviceInfoPtr> devices;
  for (size_t device_idx = 0; device_idx < num_devices; device_idx++) {
    auto device_info = device::mojom::HidDeviceInfo::New();
    device_info->guid = base::NumberToString(device_idx);
    ConnectDevice(*device_info);
    devices.push_back(std::move(device_info));
  }
  CheckHidServiceConnectedState(service_creation_type, false);

  std::vector<mojo::Remote<device::mojom::HidConnection>> connections;
  std::vector<FakeHidConnectionClient> connection_clients(num_devices);
  EXPECT_CALL(hid_delegate(), IncrementConnectionCount).Times(num_devices);
  for (size_t device_idx = 0; device_idx < num_devices; device_idx++) {
    EXPECT_CALL(hid_delegate(), GetDeviceInfo)
        .WillOnce(Return(devices[device_idx].get()));
    connections.push_back(OpenDevice(service, devices[device_idx],
                                     connection_clients[device_idx]));
  }
  CheckHidServiceConnectedState(service_creation_type, true);

  base::RunLoop run_loop;
  auto barrier = base::BarrierClosure(num_devices, run_loop.QuitClosure());
  EXPECT_CALL(hid_delegate(), DecrementConnectionCount)
      .Times(num_devices)
      .WillRepeatedly(RunClosure(barrier));
  for (const auto& device : devices) {
    DisconnectDevice(*device);
  }
  run_loop.Run();
  CheckHidServiceConnectedState(service_creation_type, false);
}

TEST_P(HidServiceTest, OpenDevicesThenRevokePermission) {
  auto service_creation_type = GetParam();
  const auto& service = GetService(service_creation_type);

  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillRepeatedly(Return(true));

  size_t num_devices = 5;
  std::vector<device::mojom::HidDeviceInfoPtr> devices;
  for (size_t device_idx = 0; device_idx < num_devices; device_idx++) {
    auto device_info = device::mojom::HidDeviceInfo::New();
    device_info->guid = base::NumberToString(device_idx);
    ConnectDevice(*device_info);
    devices.push_back(std::move(device_info));
  }
  CheckHidServiceConnectedState(service_creation_type, false);

  std::vector<mojo::Remote<device::mojom::HidConnection>> connections;
  std::vector<FakeHidConnectionClient> connection_clients(num_devices);
  EXPECT_CALL(hid_delegate(), IncrementConnectionCount).Times(num_devices);
  for (size_t device_idx = 0; device_idx < num_devices; device_idx++) {
    EXPECT_CALL(hid_delegate(), GetDeviceInfo)
        .WillOnce(Return(devices[device_idx].get()));
    connections.push_back(OpenDevice(service, devices[device_idx],
                                     connection_clients[device_idx]));
  }
  CheckHidServiceConnectedState(service_creation_type, true);

  // Simulate user revoking permission.
  EXPECT_CALL(hid_delegate(), HasDevicePermission)
      .WillRepeatedly(Return(false));
  for (const auto& device : devices) {
    EXPECT_CALL(hid_delegate(), GetDeviceInfo(_, device->guid))
        .WillOnce(Return(device.get()));
  }

  base::RunLoop disconnect_loop;
  auto disconnect_closure =
      base::BarrierClosure(num_devices, disconnect_loop.QuitClosure());
  for (auto& connection : connections) {
    connection.set_disconnect_handler(disconnect_closure);
  }

  base::RunLoop run_loop;
  auto barrier = base::BarrierClosure(num_devices, run_loop.QuitClosure());
  url::Origin origin = url::Origin::Create(GURL(kTestUrl));
  EXPECT_CALL(hid_delegate(),
              DecrementConnectionCount(GetBrowserContext(service_creation_type),
                                       origin))
      .Times(num_devices)
      .WillRepeatedly(RunClosure(barrier));
  hid_delegate().OnPermissionRevoked(origin);

  run_loop.Run();
  disconnect_loop.Run();
  CheckHidServiceConnectedState(service_creation_type, false);
  for (auto& connection : connections) {
    EXPECT_FALSE(connection.is_connected());
  }
}

TEST_P(HidServiceTest, RevokeDevicePermissionWithNullDeviceInfo) {
  auto service_creation_type = GetParam();
  const auto& service = GetService(service_creation_type);

  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillRepeatedly(Return(true));

  auto device_info = device::mojom::HidDeviceInfo::New();
  device_info->guid = kTestGuid;
  ConnectDevice(*device_info);
  CheckHidServiceConnectedState(service_creation_type, false);

  FakeHidConnectionClient connection_client;
  EXPECT_CALL(hid_delegate(), IncrementConnectionCount);
  EXPECT_CALL(hid_delegate(), GetDeviceInfo)
      .WillOnce(Return(device_info.get()));
  auto connection = OpenDevice(service, device_info, connection_client);
  CheckHidServiceConnectedState(service_creation_type, true);

  // Configure GetDeviceInfo to return nullptr, simulating unavailable device
  // info or null BrowserContext during permission revocation.
  EXPECT_CALL(hid_delegate(), GetDeviceInfo(_, kTestGuid))
      .WillOnce(Return(nullptr));

  TestFuture<void> disconnect_future;
  connection.set_disconnect_handler(disconnect_future.GetCallback());

  TestFuture<void> decrement_future;
  url::Origin origin = url::Origin::Create(GURL(kTestUrl));
  EXPECT_CALL(hid_delegate(),
              DecrementConnectionCount(GetBrowserContext(service_creation_type),
                                       origin))
      .WillOnce(RunOnceClosure(decrement_future.GetCallback()));

  hid_delegate().OnPermissionRevoked(origin);

  EXPECT_TRUE(decrement_future.Wait());
  EXPECT_TRUE(disconnect_future.Wait());
  CheckHidServiceConnectedState(service_creation_type, false);
  EXPECT_FALSE(connection.is_connected());
}

TEST_P(HidServiceTest, RevokeDevicePermissionPartialMultiDevice) {
  auto service_creation_type = GetParam();
  const auto& service = GetService(service_creation_type);

  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillRepeatedly(Return(true));

  const std::string kGuid1 = "guid-1";
  const std::string kGuid2 = "guid-2";

  auto device_info1 = device::mojom::HidDeviceInfo::New();
  device_info1->guid = kGuid1;
  ConnectDevice(*device_info1);

  auto device_info2 = device::mojom::HidDeviceInfo::New();
  device_info2->guid = kGuid2;
  ConnectDevice(*device_info2);

  CheckHidServiceConnectedState(service_creation_type, false);

  FakeHidConnectionClient connection_client1;
  FakeHidConnectionClient connection_client2;

  EXPECT_CALL(hid_delegate(), IncrementConnectionCount).Times(2);
  EXPECT_CALL(hid_delegate(), GetDeviceInfo)
      .WillOnce(Return(device_info1.get()))
      .WillOnce(Return(device_info2.get()));

  auto connection1 = OpenDevice(service, device_info1, connection_client1);
  auto connection2 = OpenDevice(service, device_info2, connection_client2);
  CheckHidServiceConnectedState(service_creation_type, true);

  // Device 1 returns nullptr for GetDeviceInfo, while Device 2 returns valid
  // info and retains permission.
  EXPECT_CALL(hid_delegate(), GetDeviceInfo(_, kGuid1))
      .WillOnce(Return(nullptr));
  EXPECT_CALL(hid_delegate(), GetDeviceInfo(_, kGuid2))
      .WillOnce(Return(device_info2.get()));
  EXPECT_CALL(hid_delegate(), HasDevicePermission(_, _, _, Ref(*device_info2)))
      .WillOnce(Return(true));

  TestFuture<void> disconnect_future1;
  connection1.set_disconnect_handler(disconnect_future1.GetCallback());

  TestFuture<void> decrement_future;
  url::Origin origin = url::Origin::Create(GURL(kTestUrl));
  EXPECT_CALL(hid_delegate(), DecrementConnectionCount(_, origin))
      .WillRepeatedly(Return());
  EXPECT_CALL(hid_delegate(),
              DecrementConnectionCount(GetBrowserContext(service_creation_type),
                                       origin))
      .WillOnce(RunOnceClosure(decrement_future.GetCallback()))
      .RetiresOnSaturation();

  hid_delegate().OnPermissionRevoked(origin);

  EXPECT_TRUE(decrement_future.Wait());
  EXPECT_TRUE(disconnect_future1.Wait());

  // Device 1 was severed and disconnected, but Device 2 remains connected.
  EXPECT_FALSE(connection1.is_connected());
  EXPECT_TRUE(connection2.is_connected());
  CheckHidServiceConnectedState(service_creation_type, true);
}

TEST_P(HidServiceTest, OpenDevicesThenHidServiceReset) {
  auto service_creation_type = GetParam();
  auto& service = GetService(service_creation_type);

  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillRepeatedly(Return(true));

  size_t num_devices = 5;
  std::vector<device::mojom::HidDeviceInfoPtr> devices;
  for (size_t device_idx = 0; device_idx < num_devices; device_idx++) {
    auto device_info = device::mojom::HidDeviceInfo::New();
    device_info->guid = base::NumberToString(device_idx);
    ConnectDevice(*device_info);
    devices.push_back(std::move(device_info));
  }
  CheckHidServiceConnectedState(service_creation_type, false);

  std::vector<mojo::Remote<device::mojom::HidConnection>> connections;
  std::vector<FakeHidConnectionClient> connection_clients(num_devices);
  EXPECT_CALL(hid_delegate(), IncrementConnectionCount).Times(num_devices);
  for (size_t device_idx = 0; device_idx < num_devices; device_idx++) {
    EXPECT_CALL(hid_delegate(), GetDeviceInfo)
        .WillOnce(Return(devices[device_idx].get()));
    connections.push_back(OpenDevice(service, devices[device_idx],
                                     connection_clients[device_idx]));
  }
  CheckHidServiceConnectedState(service_creation_type, true);

  base::RunLoop run_loop;
  auto barrier = base::BarrierClosure(num_devices, run_loop.QuitClosure());
  EXPECT_CALL(hid_delegate(), DecrementConnectionCount)
      .Times(num_devices)
      .WillRepeatedly(RunClosure(barrier));
  service.reset();
  run_loop.Run();
  CheckHidServiceConnectedState(service_creation_type, false);
}

TEST_P(HidServiceFidoTest, FidoDeviceAllowedWithPrivilegedOrigin) {
  auto service_creation_type = std::get<0>(GetParam());
  const auto& service = GetService(service_creation_type);
  const bool is_fido_allowed = std::get<1>(GetParam());

  // Wait for GetDevices to return to ensure the client has been set. HidService
  // checks if the origin is allowed to access FIDO reports before returning the
  // device information to the client.
  url::Origin origin = url::Origin::Create(GURL(kTestUrl));
  EXPECT_CALL(hid_delegate(), IsFidoAllowedForOrigin(_, origin))
      .WillOnce(Return(is_fido_allowed));
  base::RunLoop get_devices_loop;
  service->GetDevices(base::BindLambdaForTesting(
      [&](std::vector<device::mojom::HidDeviceInfoPtr> d) {
        EXPECT_TRUE(d.empty());
        get_devices_loop.Quit();
      }));
  get_devices_loop.Run();

  // Create a FIDO device with two reports. Both reports are protected, which
  // would normally cause the device to be blocked.
  auto device_info = CreateFidoDevice();
  ASSERT_EQ(device_info->collections.size(), 1u);
  ASSERT_EQ(device_info->collections[0]->input_reports.size(), 1u);
  EXPECT_EQ(device_info->collections[0]->input_reports[0]->report_id, 0u);
  ASSERT_EQ(device_info->collections[0]->output_reports.size(), 1u);
  EXPECT_EQ(device_info->collections[0]->output_reports[0]->report_id, 0u);
  EXPECT_TRUE(device_info->collections[0]->feature_reports.empty());
  ASSERT_TRUE(device_info->protected_input_report_ids);
  EXPECT_THAT(*device_info->protected_input_report_ids, ElementsAre(0));
  ASSERT_TRUE(device_info->protected_output_report_ids);
  EXPECT_THAT(*device_info->protected_output_report_ids, ElementsAre(0));
  ASSERT_TRUE(device_info->protected_output_report_ids);
  EXPECT_TRUE(device_info->protected_feature_report_ids->empty());

  // Add the device to the HidManager. HidService checks if the origin is
  // allowed to access FIDO reports before dispatching DeviceAdded to its
  // clients. If the origin is allowed to access FIDO reports, the
  // information about those reports should be included. If the origin is not
  // allowed to access FIDO reports, the device is blocked and DeviceAdded is
  // not called.
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  EXPECT_CALL(hid_delegate(), IsFidoAllowedForOrigin(_, origin))
      .WillOnce(Return(is_fido_allowed));
  base::RunLoop device_added_loop;
  if (is_fido_allowed) {
    EXPECT_CALL(hid_manager_client(), DeviceAdded).WillOnce([&](auto d) {
      EXPECT_EQ(d->collections.size(), 1u);
      if (!d->collections.empty()) {
        EXPECT_EQ(d->collections[0]->input_reports.size(), 1u);
        EXPECT_EQ(d->collections[0]->output_reports.size(), 1u);
        EXPECT_EQ(d->collections[0]->feature_reports.size(), 0u);
      }
      device_added_loop.Quit();
    });
  }
  ConnectDevice(*device_info);
  if (is_fido_allowed)
    device_added_loop.Run();

  // Update the device. HidService checks if the origin is allowed to access
  // FIDO reports before dispatching DeviceChanged to its clients.
  //
  // The updated device includes a second top-level collection containing a
  // feature report. The second top-level collection does not have a protected
  // usage and should be included whether or not the origin is allowed to access
  // FIDO reports.
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  EXPECT_CALL(hid_delegate(), IsFidoAllowedForOrigin(_, origin))
      .WillOnce(Return(is_fido_allowed));
  base::RunLoop device_changed_loop;
  EXPECT_CALL(hid_manager_client(), DeviceChanged).WillOnce([&](auto d) {
    if (is_fido_allowed) {
      EXPECT_EQ(d->collections.size(), 2u);
      if (d->collections.size() >= 2) {
        EXPECT_EQ(d->collections[0]->input_reports.size(), 1u);
        EXPECT_EQ(d->collections[0]->output_reports.size(), 1u);
        EXPECT_EQ(d->collections[0]->feature_reports.size(), 0u);
        EXPECT_EQ(d->collections[1]->input_reports.size(), 0u);
        EXPECT_EQ(d->collections[1]->output_reports.size(), 0u);
        EXPECT_EQ(d->collections[1]->feature_reports.size(), 1u);
      }
    } else {
      EXPECT_EQ(d->collections.size(), 1u);
      if (d->collections.size() >= 1) {
        EXPECT_EQ(d->collections[0]->input_reports.size(), 0u);
        EXPECT_EQ(d->collections[0]->output_reports.size(), 0u);
        EXPECT_EQ(d->collections[0]->feature_reports.size(), 1u);
      }
    }
    device_changed_loop.Quit();
  });
  auto collection = device::mojom::HidCollectionInfo::New();
  collection->usage = device::mojom::HidUsageAndPage::New(
      device::mojom::kGenericDesktopJoystick,
      device::mojom::kPageGenericDesktop);
  collection->collection_type = device::mojom::kHIDCollectionTypeApplication;
  collection->feature_reports.push_back(
      device::mojom::HidReportDescription::New());
  auto updated_device_info = device_info.Clone();
  updated_device_info->collections.push_back(std::move(collection));
  UpdateDevice(*updated_device_info);
  device_changed_loop.Run();

  // Open a connection. HidService checks if the origin is allowed to access
  // FIDO reports before creating a HidConnection.
  EXPECT_CALL(hid_delegate(), IsFidoAllowedForOrigin(_, origin))
      .WillOnce(Return(is_fido_allowed));
  mojo::PendingRemote<device::mojom::HidConnectionClient> hid_connection_client;
  connection_client()->Bind(
      hid_connection_client.InitWithNewPipeAndPassReceiver());
  base::RunLoop connect_loop;
  mojo::Remote<device::mojom::HidConnection> connection;
  EXPECT_CALL(hid_delegate(), GetDeviceInfo)
      .WillOnce(Return(device_info.get()));
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  EXPECT_CALL(hid_delegate(),
              IncrementConnectionCount(GetBrowserContext(service_creation_type),
                                       url::Origin::Create(GURL(kTestUrl))));
  service->Connect(
      device_info->guid, std::move(hid_connection_client),
      base::BindLambdaForTesting(
          [&](mojo::PendingRemote<device::mojom::HidConnection> c) {
            connection.Bind(std::move(c));
            connect_loop.Quit();
          }));
  connect_loop.Run();
  EXPECT_TRUE(connection.is_connected());

  // Try reading from the connection. The read should succeed if the connection
  // is allowed to receive FIDO reports.
  base::RunLoop read_loop;
  connection->Read(base::BindLambdaForTesting(
      [&](bool success, uint8_t report_id,
          const std::optional<std::vector<uint8_t>>& buffer) {
        EXPECT_EQ(success, is_fido_allowed);
        read_loop.Quit();
      }));
  read_loop.Run();

  // Try writing to the connection. The write should succeed if the connection
  // is allowed to send FIDO reports.
  //
  // Writing to FakeHidConnection will only succeed if the report data is
  // exactly "o-report".
  base::RunLoop write_loop;
  std::vector<uint8_t> buffer = {'o', '-', 'r', 'e', 'p', 'o', 'r', 't'};
  connection->Write(/*report_id=*/0, buffer,
                    base::BindLambdaForTesting([&](bool success) {
                      EXPECT_EQ(success, is_fido_allowed);
                      write_loop.Quit();
                    }));
  write_loop.Run();

  // Disconnect the device. HidService checks if the origin is allowed to access
  // FIDO reports before dispatching DeviceRemoved to its clients. The
  // information about FIDO reports should only be included if the origin is
  // allowed to access FIDO reports.
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(true));
  EXPECT_CALL(hid_delegate(), IsFidoAllowedForOrigin(_, origin))
      .WillOnce(Return(is_fido_allowed));
  base::RunLoop device_removed_loop;
  EXPECT_CALL(hid_manager_client(), DeviceRemoved).WillOnce([&](auto d) {
    if (is_fido_allowed) {
      EXPECT_EQ(d->collections.size(), 2u);
      if (d->collections.size() >= 2) {
        EXPECT_EQ(d->collections[0]->input_reports.size(), 1u);
        EXPECT_EQ(d->collections[0]->output_reports.size(), 1u);
        EXPECT_EQ(d->collections[0]->feature_reports.size(), 0u);
        EXPECT_EQ(d->collections[1]->input_reports.size(), 0u);
        EXPECT_EQ(d->collections[1]->output_reports.size(), 0u);
        EXPECT_EQ(d->collections[1]->feature_reports.size(), 1u);
      }
    } else {
      EXPECT_EQ(d->collections.size(), 1u);
      if (d->collections.size() >= 1) {
        EXPECT_EQ(d->collections[0]->input_reports.size(), 0u);
        EXPECT_EQ(d->collections[0]->output_reports.size(), 0u);
        EXPECT_EQ(d->collections[0]->feature_reports.size(), 1u);
      }
    }
    device_removed_loop.Quit();
  });
  EXPECT_CALL(hid_delegate(),
              DecrementConnectionCount(GetBrowserContext(service_creation_type),
                                       url::Origin::Create(GURL(kTestUrl))));
  DisconnectDevice(*updated_device_info);
  device_removed_loop.Run();
}

TEST_P(HidServiceFidoTest, TitanDeviceAllowedWithPrivilegedOrigin) {
  const bool is_fido_allowed = std::get<1>(GetParam());
  url::Origin origin = url::Origin::Create(GURL(kTestUrl));
  ON_CALL(hid_delegate(), IsFidoAllowedForOrigin(_, origin))
      .WillByDefault(Return(is_fido_allowed));
  ON_CALL(hid_delegate(), IsKnownSecurityKey).WillByDefault(Return(true));
  ON_CALL(hid_delegate(), HasDevicePermission).WillByDefault(Return(true));

  auto service_creation_type = std::get<0>(GetParam());
  const auto& service = GetService(service_creation_type);

  // Wait for GetDevices to return to ensure the client has been set. HidService
  // checks if the origin is allowed to access FIDO reports before returning the
  // device information to the client.
  TestFuture<std::vector<device::mojom::HidDeviceInfoPtr>> get_devices_future;
  service->GetDevices(get_devices_future.GetCallback());
  EXPECT_TRUE(get_devices_future.Get().empty());

  // Create a Titan device and check that it has the expected FIDO reports and
  // they are protected.
  auto titan_info = CreateTitanFidoDevice();
  ASSERT_EQ(titan_info->collections.size(), 1u);
  ASSERT_TRUE(titan_info->collections[0]->usage);
  EXPECT_EQ(titan_info->collections[0]->usage->usage_page,
            device::mojom::kPageFido);
  EXPECT_EQ(titan_info->collections[0]->usage->usage, 1u);
  ASSERT_EQ(titan_info->collections[0]->input_reports.size(), 1u);
  EXPECT_EQ(titan_info->collections[0]->input_reports[0]->report_id, 0u);
  ASSERT_EQ(titan_info->collections[0]->output_reports.size(), 1u);
  EXPECT_EQ(titan_info->collections[0]->output_reports[0]->report_id, 0u);
  EXPECT_TRUE(titan_info->collections[0]->feature_reports.empty());
  ASSERT_TRUE(titan_info->protected_input_report_ids);
  EXPECT_THAT(*titan_info->protected_input_report_ids, ElementsAre(0));
  ASSERT_TRUE(titan_info->protected_output_report_ids);
  EXPECT_THAT(*titan_info->protected_output_report_ids, ElementsAre(0));
  ASSERT_TRUE(titan_info->protected_output_report_ids);
  EXPECT_TRUE(titan_info->protected_feature_report_ids->empty());

  // Create a Titan non-FIDO device and check that its reports are protected.
  auto sibling_info = CreateTitanSiblingDevice();
  ASSERT_EQ(sibling_info->collections.size(), 1u);
  ASSERT_TRUE(sibling_info->collections[0]->usage);
  EXPECT_EQ(sibling_info->collections[0]->usage->usage_page,
            device::mojom::kPageVendor);
  EXPECT_EQ(sibling_info->collections[0]->usage->usage, 1u);
  ASSERT_EQ(sibling_info->collections[0]->input_reports.size(), 1u);
  EXPECT_EQ(sibling_info->collections[0]->input_reports[0]->report_id, 0u);
  ASSERT_EQ(sibling_info->collections[0]->output_reports.size(), 1u);
  EXPECT_EQ(sibling_info->collections[0]->output_reports[0]->report_id, 0u);
  EXPECT_TRUE(sibling_info->collections[0]->feature_reports.empty());
  ASSERT_TRUE(sibling_info->protected_input_report_ids);
  EXPECT_THAT(*sibling_info->protected_input_report_ids, ElementsAre(0));
  ASSERT_TRUE(sibling_info->protected_output_report_ids);
  EXPECT_THAT(*sibling_info->protected_output_report_ids, ElementsAre(0));
  ASSERT_TRUE(sibling_info->protected_output_report_ids);
  EXPECT_TRUE(sibling_info->protected_feature_report_ids->empty());

  // Add the devices to the HidManager. HidService checks if the origin is
  // allowed to access FIDO reports before dispatching DeviceAdded to its
  // clients. If the origin is allowed to access FIDO reports, the
  // information about those reports should be included. If the origin is not
  // allowed to access FIDO reports, the device is blocked and DeviceAdded is
  // not called.
  TestFuture<device::mojom::HidDeviceInfoPtr> titan_added_future;
  EXPECT_CALL(hid_manager_client(), DeviceAdded).Times(0);
  if (is_fido_allowed) {
    EXPECT_CALL(hid_manager_client(), DeviceAdded)
        .WillOnce(InvokeFuture(titan_added_future));
  }
  ConnectDevice(*titan_info);
  if (is_fido_allowed) {
    const auto& device_info = *titan_added_future.Get();
    EXPECT_EQ(device_info.collections.size(), 1u);
    if (!device_info.collections.empty()) {
      EXPECT_EQ(device_info.collections[0]->input_reports.size(), 1u);
      EXPECT_EQ(device_info.collections[0]->output_reports.size(), 1u);
      EXPECT_EQ(device_info.collections[0]->feature_reports.size(), 0u);
    }
  }
  TestFuture<device::mojom::HidDeviceInfoPtr> sibling_added_future;
  if (is_fido_allowed) {
    EXPECT_CALL(hid_manager_client(), DeviceAdded)
        .WillOnce(InvokeFuture(sibling_added_future));
  }
  ConnectDevice(*sibling_info);
  if (is_fido_allowed) {
    const auto& device_info = *sibling_added_future.Get();
    EXPECT_EQ(device_info.collections.size(), 1u);
    if (!device_info.collections.empty()) {
      EXPECT_EQ(device_info.collections[0]->input_reports.size(), 1u);
      EXPECT_EQ(device_info.collections[0]->output_reports.size(), 1u);
      EXPECT_EQ(device_info.collections[0]->feature_reports.size(), 0u);
    }
  }
}

TEST_P(HidServiceFidoTest, NestedFidoDeviceAllowedWithPrivilegedOrigin) {
  auto service_creation_type = std::get<0>(GetParam());
  const auto& service = GetService(service_creation_type);
  const bool is_fido_allowed = std::get<1>(GetParam());

  url::Origin origin = url::Origin::Create(GURL(kTestUrl));
  EXPECT_CALL(hid_delegate(), IsFidoAllowedForOrigin(_, origin))
      .WillRepeatedly(Return(is_fido_allowed));
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillRepeatedly(Return(true));

  TestFuture<std::vector<device::mojom::HidDeviceInfoPtr>> get_devices_future;
  service->GetDevices(get_devices_future.GetCallback());
  EXPECT_TRUE(get_devices_future.Get().empty());

  auto device_info = CreateNestedFidoDevice();
  ASSERT_EQ(device_info->collections.size(), 1u);
  EXPECT_EQ(device_info->collections[0]->usage->usage_page,
            device::mojom::kPageVendor);
  ASSERT_EQ(device_info->collections[0]->children.size(), 1u);
  EXPECT_EQ(device_info->collections[0]->children[0]->usage->usage_page,
            device::mojom::kPageFido);

  TestFuture<device::mojom::HidDeviceInfoPtr> device_added_future;
  if (is_fido_allowed) {
    EXPECT_CALL(hid_manager_client(), DeviceAdded)
        .WillOnce(InvokeFuture(device_added_future));
  } else {
    EXPECT_CALL(hid_manager_client(), DeviceAdded).Times(0);
  }
  ConnectDevice(*device_info);
  if (is_fido_allowed) {
    const auto& d = *device_added_future.Get();
    ASSERT_EQ(d.collections.size(), 1u);
    ASSERT_EQ(d.collections[0]->children.size(), 1u);
    EXPECT_EQ(d.collections[0]->children[0]->input_reports.size(), 1u);
    EXPECT_EQ(d.collections[0]->children[0]->output_reports.size(), 1u);
  } else {
    FlushHidServicePipe(service_);
  }

  TestFuture<device::mojom::HidDeviceInfoPtr> device_changed_future;
  EXPECT_CALL(hid_manager_client(), DeviceChanged)
      .WillOnce(InvokeFuture(device_changed_future));

  auto joystick = device::mojom::HidCollectionInfo::New();
  joystick->usage = device::mojom::HidUsageAndPage::New(
      device::mojom::kGenericDesktopJoystick,
      device::mojom::kPageGenericDesktop);
  joystick->collection_type = device::mojom::kHIDCollectionTypeApplication;
  joystick->feature_reports.push_back(
      device::mojom::HidReportDescription::New());

  auto updated_device_info = device_info.Clone();
  updated_device_info->collections.push_back(std::move(joystick));
  UpdateDevice(*updated_device_info);
  const auto& changed_d = *device_changed_future.Get();
  if (is_fido_allowed) {
    ASSERT_EQ(changed_d.collections.size(), 2u);
    EXPECT_EQ(changed_d.collections[0]->usage->usage_page,
              device::mojom::kPageVendor);
    ASSERT_EQ(changed_d.collections[0]->children.size(), 1u);
    EXPECT_EQ(changed_d.collections[1]->usage->usage_page,
              device::mojom::kPageGenericDesktop);
    EXPECT_EQ(changed_d.collections[1]->usage->usage,
              device::mojom::kGenericDesktopJoystick);
  } else {
    ASSERT_EQ(changed_d.collections.size(), 1u);
    EXPECT_EQ(changed_d.collections[0]->usage->usage_page,
              device::mojom::kPageGenericDesktop);
    EXPECT_EQ(changed_d.collections[0]->usage->usage,
              device::mojom::kGenericDesktopJoystick);
  }

  TestFuture<device::mojom::HidDeviceInfoPtr> device_removed_future;
  EXPECT_CALL(hid_manager_client(), DeviceRemoved)
      .WillOnce(InvokeFuture(device_removed_future));
  DisconnectDevice(*updated_device_info);
  const auto& removed_d = *device_removed_future.Get();
  if (is_fido_allowed) {
    EXPECT_EQ(removed_d.collections.size(), 2u);
  } else {
    EXPECT_EQ(removed_d.collections.size(), 1u);
  }
}

TEST_P(HidServiceTest, NestedKeyboardDeviceBlocked) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kWebHidRecursiveFiltering);

  auto service_creation_type = GetParam();
  GetService(service_creation_type);

  // Set up global expectations for the delegate.
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillRepeatedly(Return(true));

  auto device_info = CreateNestedKeyboardDevice();
  ASSERT_EQ(device_info->collections.size(), 1u);
  EXPECT_EQ(device_info->collections[0]->usage->usage_page,
            device::mojom::kPageVendor);
  ASSERT_EQ(device_info->collections[0]->children.size(), 1u);
  EXPECT_EQ(device_info->collections[0]->children[0]->usage->usage_page,
            device::mojom::kPageGenericDesktop);
  EXPECT_EQ(device_info->collections[0]->children[0]->usage->usage,
            device::mojom::kGenericDesktopKeyboard);

  EXPECT_CALL(hid_manager_client(), DeviceAdded).Times(0);
  ConnectDevice(*device_info);
  FlushHidServicePipe(service_);

  base::RunLoop device_changed_loop;
  EXPECT_CALL(hid_manager_client(), DeviceChanged).WillOnce([&](auto d) {
    EXPECT_EQ(d->collections.size(), 1u);
    EXPECT_EQ(d->collections[0]->usage->usage_page,
              device::mojom::kPageGenericDesktop);
    EXPECT_EQ(d->collections[0]->usage->usage,
              device::mojom::kGenericDesktopJoystick);
    device_changed_loop.Quit();
  });

  auto joystick = device::mojom::HidCollectionInfo::New();
  joystick->usage = device::mojom::HidUsageAndPage::New(
      device::mojom::kGenericDesktopJoystick,
      device::mojom::kPageGenericDesktop);
  joystick->collection_type = device::mojom::kHIDCollectionTypeApplication;
  joystick->feature_reports.push_back(
      device::mojom::HidReportDescription::New());

  auto updated_device_info = device_info.Clone();
  updated_device_info->collections.push_back(std::move(joystick));
  UpdateDevice(*updated_device_info);
  device_changed_loop.Run();

  base::RunLoop device_removed_loop;
  EXPECT_CALL(hid_manager_client(), DeviceRemoved).WillOnce([&](auto d) {
    EXPECT_EQ(d->collections.size(), 1u);
    device_removed_loop.Quit();
  });
  DisconnectDevice(*updated_device_info);
  device_removed_loop.Run();
}

TEST_P(HidServiceTest, BootMouseDeviceBlocked) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kWebHidRecursiveFiltering);

  auto service_creation_type = GetParam();
  const auto& service = GetService(service_creation_type);

  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillRepeatedly(Return(true));

  auto device_info = CreateBootMouseDevice();
  ASSERT_EQ(device_info->collections.size(), 1u);
  EXPECT_EQ(device_info->collections[0]->usage->usage_page,
            device::mojom::kPageGenericDesktop);
  EXPECT_EQ(device_info->collections[0]->usage->usage,
            device::mojom::kGenericDesktopMouse);
  EXPECT_EQ(device_info->collections[0]->collection_type,
            device::mojom::kHIDCollectionTypeApplication);
  ASSERT_EQ(device_info->collections[0]->children.size(), 1u);
  EXPECT_EQ(device_info->collections[0]->children[0]->usage->usage_page,
            device::mojom::kPageGenericDesktop);
  EXPECT_EQ(device_info->collections[0]->children[0]->usage->usage,
            device::mojom::kGenericDesktopPointer);
  EXPECT_EQ(device_info->collections[0]->children[0]->collection_type,
            device::mojom::kHIDCollectionTypePhysical);

  // Directly verify RemoveProtectedReports prunes both child and TLC.
  auto cloned_device_info = device_info.Clone();
  HidService::RemoveProtectedReports(*cloned_device_info,
                                     /*is_known_security_key=*/false,
                                     /*is_fido_allowed=*/false);
  EXPECT_TRUE(cloned_device_info->collections.empty());

  EXPECT_CALL(hid_manager_client(), DeviceAdded).Times(0);
  ConnectDevice(*device_info);
  FlushHidServicePipe(service);

  TestFuture<std::vector<device::mojom::HidDeviceInfoPtr>> devices_future;
  service->GetDevices(devices_future.GetCallback());
  EXPECT_TRUE(devices_future.Get().empty());
}

TEST_P(HidServiceTest, CompositeDeviceWithMousePruned) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kWebHidRecursiveFiltering);

  auto service_creation_type = GetParam();
  const auto& service = GetService(service_creation_type);

  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillRepeatedly(Return(true));

  auto device_info = CreateBootMouseDevice();
  // Append a non-protected joystick TLC.
  auto joystick = device::mojom::HidCollectionInfo::New();
  joystick->usage = device::mojom::HidUsageAndPage::New(
      device::mojom::kGenericDesktopJoystick,
      device::mojom::kPageGenericDesktop);
  joystick->collection_type = device::mojom::kHIDCollectionTypeApplication;
  joystick->feature_reports.push_back(
      device::mojom::HidReportDescription::New());
  device_info->collections.push_back(std::move(joystick));
  ASSERT_EQ(device_info->collections.size(), 2u);

  TestFuture<device::mojom::HidDeviceInfoPtr> device_added_future;
  EXPECT_CALL(hid_manager_client(), DeviceAdded)
      .WillOnce(InvokeFuture(device_added_future));
  ConnectDevice(*device_info);

  // Only the joystick collection should survive; the mouse TLC and its nested
  // physical collection should be completely pruned.
  const auto& added_device = *device_added_future.Get();
  ASSERT_EQ(added_device.collections.size(), 1u);
  EXPECT_EQ(added_device.collections[0]->usage->usage_page,
            device::mojom::kPageGenericDesktop);
  EXPECT_EQ(added_device.collections[0]->usage->usage,
            device::mojom::kGenericDesktopJoystick);
  EXPECT_TRUE(added_device.collections[0]->children.empty());

  TestFuture<std::vector<device::mojom::HidDeviceInfoPtr>> devices_future;
  service->GetDevices(devices_future.GetCallback());
  const auto& devices = devices_future.Get();
  ASSERT_EQ(devices.size(), 1u);
  ASSERT_EQ(devices[0]->collections.size(), 1u);
  EXPECT_EQ(devices[0]->collections[0]->usage->usage,
            device::mojom::kGenericDesktopJoystick);
}

const HidServiceCreationType kServiceCreationTypes[]{
    kCreateUsingRenderFrameHost,
    kCreateUsingDedicatedWorker,
    kCreateUsingServiceWorkerContextCore,
};

INSTANTIATE_TEST_SUITE_P(
    HidServiceTests,
    HidServiceTest,
    testing::ValuesIn(kServiceCreationTypes),
    [](const ::testing::TestParamInfo<HidServiceCreationType>& info) {
      return HidServiceCreationTypeToString(info.param);
    });

const bool kIsFidoAllowed[]{
    false,
    true,
};

INSTANTIATE_TEST_SUITE_P(
    HidServiceFidoTests,
    HidServiceFidoTest,
    testing::Combine(testing::ValuesIn(kServiceCreationTypes),
                     testing::ValuesIn(kIsFidoAllowed)),
    [](const ::testing::TestParamInfo<std::tuple<HidServiceCreationType, bool>>&
           info) {
      return base::StringPrintf(
          "%s_%s",
          HidServiceCreationTypeToString(std::get<0>(info.param)).c_str(),
          std::get<1>(info.param) ? "FidoAllowed" : "FidoNotAllowed");
    });

TEST_F(HidServiceServiceWorkerBrowserContextDestroyedTest, GetDevices) {
  auto device_info = CreateDeviceWithOneReport();
  ConnectDevice(*device_info);
  DestroyBrowserContext();

  TestFuture<std::vector<device::mojom::HidDeviceInfoPtr>> devices_future;
  service_->GetDevices(devices_future.GetCallback());
  EXPECT_EQ(0u, devices_future.Get().size());
}

TEST_F(HidServiceServiceWorkerBrowserContextDestroyedTest, Connect) {
  auto device_info = CreateDeviceWithOneReport();
  ConnectDevice(*device_info);
  mojo::PendingRemote<device::mojom::HidConnectionClient> hid_connection_client;
  connection_client()->Bind(
      hid_connection_client.InitWithNewPipeAndPassReceiver());
  DestroyBrowserContext();

  TestFuture<mojo::PendingRemote<device::mojom::HidConnection>>
      connection_future;
  service_->Connect(kTestGuid, std::move(hid_connection_client),
                    connection_future.GetCallback());
  EXPECT_FALSE(connection_future.Get().is_valid());
}

TEST_F(HidServiceServiceWorkerBrowserContextDestroyedTest, Forget) {
  auto device_info = CreateDeviceWithOneReport();
  ConnectDevice(*device_info);

  DestroyBrowserContext();
  EXPECT_CALL(hid_delegate(), RevokeDevicePermission).Times(0);
  TestFuture<bool> future;
  service_->Forget(std::move(device_info), future.GetCallback());
  EXPECT_FALSE(future.Get());
}

TEST_F(HidServiceServiceWorkerBrowserContextDestroyedTest, RejectOpaqueOrigin) {
  // Create a fake dispatch context to trigger a bad message in.
  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;

  auto response_headers =
      base::MakeRefCounted<net::HttpResponseHeaders>(std::string());
  response_headers->SetHeader("Content-Security-Policy",
                              "sandbox allow-scripts");
  auto* web_contents = static_cast<TestWebContents*>(
      web_contents_factory_.CreateWebContents(&browser_context_));
  auto navigation_simulator = NavigationSimulator::CreateRendererInitiated(
      GURL("http://whatever.com"), web_contents->GetPrimaryMainFrame());
  navigation_simulator->SetResponseHeaders(response_headers);
  navigation_simulator->Start();
  navigation_simulator->Commit();

  mojo::Remote<blink::mojom::HidService> service;
  web_contents->GetPrimaryMainFrame()->GetHidService(
      service.BindNewPipeAndPassReceiver());

  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "WebHID is not allowed from an opaque origin.");
}

TEST_F(HidServiceBaseTest, CreateBlockedWhenHidNotAllowedForFrame) {
  EXPECT_CALL(hid_delegate(), IsHidAllowedForFrame(_)).WillOnce(Return(false));
  mojo::Remote<blink::mojom::HidService> service;
  auto* web_contents = static_cast<TestWebContents*>(
      web_contents_factory_.CreateWebContents(&browser_context_));
  web_contents->NavigateAndCommit(GURL("https://example.com/"));
  TestFuture<void> disconnect_future;
  web_contents->GetPrimaryMainFrame()->GetHidService(
      service.BindNewPipeAndPassReceiver());
  service.set_disconnect_handler(disconnect_future.GetCallback());
  ASSERT_TRUE(disconnect_future.Wait());
  EXPECT_FALSE(service.is_connected());
}

TEST_F(HidServiceBaseTest,
       RemoveProtectedReportsSiblingCollectionsWithoutReportIds) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kWebHidRecursiveFiltering);

  // A device without report IDs where a vendor collection precedes a keyboard
  // collection sharing report ID 0. Both collections should be pruned so the
  // protected report is not exposed.
  auto device_info = device::mojom::HidDeviceInfo::New();
  auto vendor_collection = device::mojom::HidCollectionInfo::New();
  vendor_collection->usage =
      device::mojom::HidUsageAndPage::New(1, device::mojom::kPageVendor);
  vendor_collection->collection_type =
      device::mojom::kHIDCollectionTypeApplication;
  vendor_collection->input_reports.push_back(
      device::mojom::HidReportDescription::New());

  auto keyboard_collection = device::mojom::HidCollectionInfo::New();
  keyboard_collection->usage = device::mojom::HidUsageAndPage::New(
      device::mojom::kGenericDesktopKeyboard,
      device::mojom::kPageGenericDesktop);
  keyboard_collection->collection_type =
      device::mojom::kHIDCollectionTypeApplication;
  keyboard_collection->input_reports.push_back(
      device::mojom::HidReportDescription::New());

  device_info->collections.push_back(std::move(vendor_collection));
  device_info->collections.push_back(std::move(keyboard_collection));

  HidService::RemoveProtectedReports(*device_info,
                                     /*is_known_security_key=*/false,
                                     /*is_fido_allowed=*/false);
  EXPECT_TRUE(device_info->collections.empty());

  // Unprotected sibling collections without report IDs should both remain.
  auto unprotected_device = device::mojom::HidDeviceInfo::New();
  auto vendor1 = device::mojom::HidCollectionInfo::New();
  vendor1->usage =
      device::mojom::HidUsageAndPage::New(1, device::mojom::kPageVendor);
  vendor1->collection_type = device::mojom::kHIDCollectionTypeApplication;
  vendor1->input_reports.push_back(device::mojom::HidReportDescription::New());

  auto vendor2 = device::mojom::HidCollectionInfo::New();
  vendor2->usage =
      device::mojom::HidUsageAndPage::New(2, device::mojom::kPageVendor);
  vendor2->collection_type = device::mojom::kHIDCollectionTypeApplication;
  vendor2->input_reports.push_back(device::mojom::HidReportDescription::New());

  unprotected_device->collections.push_back(std::move(vendor1));
  unprotected_device->collections.push_back(std::move(vendor2));

  HidService::RemoveProtectedReports(*unprotected_device,
                                     /*is_known_security_key=*/false,
                                     /*is_fido_allowed=*/false);
  EXPECT_EQ(unprotected_device->collections.size(), 2u);
}

TEST_F(HidServiceBaseTest,
       RemoveProtectedReportsSiblingCollectionsWithSharedReportId) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kWebHidRecursiveFiltering);

  // A device with numbered reports where a vendor collection declares report
  // IDs 1 and 2, and a sibling keyboard collection also declares report ID 1.
  // Report ID 1 should be removed from both collections while report ID 2
  // remains exposed on the vendor collection.
  auto device_info = device::mojom::HidDeviceInfo::New();
  device_info->has_report_id = true;

  auto vendor_collection = device::mojom::HidCollectionInfo::New();
  vendor_collection->usage =
      device::mojom::HidUsageAndPage::New(1, device::mojom::kPageVendor);
  vendor_collection->collection_type =
      device::mojom::kHIDCollectionTypeApplication;
  auto vendor_report_1 = device::mojom::HidReportDescription::New();
  vendor_report_1->report_id = 1;
  auto vendor_report_2 = device::mojom::HidReportDescription::New();
  vendor_report_2->report_id = 2;
  vendor_collection->input_reports.push_back(std::move(vendor_report_1));
  vendor_collection->input_reports.push_back(std::move(vendor_report_2));

  auto keyboard_collection = device::mojom::HidCollectionInfo::New();
  keyboard_collection->usage = device::mojom::HidUsageAndPage::New(
      device::mojom::kGenericDesktopKeyboard,
      device::mojom::kPageGenericDesktop);
  keyboard_collection->collection_type =
      device::mojom::kHIDCollectionTypeApplication;
  auto keyboard_report_1 = device::mojom::HidReportDescription::New();
  keyboard_report_1->report_id = 1;
  keyboard_collection->input_reports.push_back(std::move(keyboard_report_1));

  device_info->collections.push_back(std::move(vendor_collection));
  device_info->collections.push_back(std::move(keyboard_collection));

  HidService::RemoveProtectedReports(*device_info,
                                     /*is_known_security_key=*/false,
                                     /*is_fido_allowed=*/false);
  ASSERT_EQ(device_info->collections.size(), 1u);
  EXPECT_EQ(device_info->collections[0]->usage->usage_page,
            device::mojom::kPageVendor);
  ASSERT_EQ(device_info->collections[0]->input_reports.size(), 1u);
  EXPECT_EQ(device_info->collections[0]->input_reports[0]->report_id, 2u);
}

TEST_P(HidServiceTest, ConnectionFailedWithoutPermission) {
  auto service_creation_type = GetParam();
  const auto& service = GetService(service_creation_type);

  // Create a new device.
  auto device_info = device::mojom::HidDeviceInfo::New();
  device_info->guid = kTestGuid;
  ConnectDevice(*device_info);

  // Connect the device.
  mojo::PendingRemote<device::mojom::HidConnectionClient> hid_connection_client;
  connection_client()->Bind(
      hid_connection_client.InitWithNewPipeAndPassReceiver());

  CheckHidServiceConnectedState(service_creation_type, false);

  TestFuture<mojo::PendingRemote<device::mojom::HidConnection>>
      pending_remote_future;
  EXPECT_CALL(hid_delegate(), GetDeviceInfo)
      .WillOnce(Return(device_info.get()));
  EXPECT_CALL(hid_delegate(), HasDevicePermission).WillOnce(Return(false));
  service->Connect(kTestGuid, std::move(hid_connection_client),
                   pending_remote_future.GetCallback());
  EXPECT_FALSE(pending_remote_future.Take());
  CheckHidServiceConnectedState(service_creation_type, false);
}

}  // namespace content
