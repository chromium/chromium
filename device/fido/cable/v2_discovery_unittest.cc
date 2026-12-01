// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/fido/cable/v2_discovery.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/check_op.h"
#include "base/containers/to_array.h"
#include "base/functional/callback.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "crypto/random.h"
#include "device/bluetooth/bluetooth_adapter_factory.h"
#include "device/fido/cable/cable_mock_bluetooth_adapter.h"
#include "device/fido/cable/fido_tunnel_device.h"
#include "device/fido/cable/pairing.h"
#include "device/fido/cable/v2_authenticator.h"
#include "device/fido/cable/v2_constants.h"
#include "device/fido/cable/v2_handshake.h"
#include "device/fido/cable/v2_test_util.h"
#include "device/fido/fido_authenticator.h"
#include "device/fido/mock_fido_discovery_observer.h"
#include "device/fido/public/features.h"
#include "device/fido/public/fido_constants.h"
#include "net/base/isolation_info.h"
#include "net/base/network_anonymization_key.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/test/test_network_context.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/boringssl/src/include/openssl/ec.h"
#include "third_party/boringssl/src/include/openssl/ec_key.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "device/bluetooth/bluetooth_low_energy_scan_filter.h"
#include "device/bluetooth/floss/floss_features.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_MAC)
#include "device/fido/mac/util.h"
#endif

using ::testing::_;
using ::testing::NiceMock;

namespace device::cablev2 {
namespace {

ACTION_P(ReturnFromAsyncCall, closure) {
  closure.Run();
}

class MockTunnelServer : public network::TestNetworkContext {
 public:
  // Too many arguments for gmock. :(
  void CreateWebSocket(
      const GURL& url,
      const std::vector<std::string>& requested_protocols,
      net::StorageAccessApiStatus storage_access_api_status,
      const net::IsolationInfo& isolation_info,
      std::vector<network::mojom::HttpHeaderPtr> additional_headers,
      const network::OriginatingProcessId& process_id,
      const url::Origin& origin,
      network::mojom::ClientSecurityStatePtr client_security_state,
      uint32_t options,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
      mojo::PendingRemote<network::mojom::WebSocketHandshakeClient>
          handshake_client,
      mojo::PendingRemote<network::mojom::URLLoaderNetworkServiceObserver>
          url_loader_network_observer,
      mojo::PendingRemote<network::mojom::WebSocketAuthenticationHandler>
          auth_handler,
      mojo::PendingRemote<network::mojom::TrustedHeaderClient> header_client,
      const std::optional<base::UnguessableToken>& throttling_profile_id,
      const base::UnguessableToken& network_restrictions_id,
      network::mojom::IPAddressSpace target_address_space,
      std::optional<int64_t> target_network) override {
    create_called_ = true;
    isolation_info_ = isolation_info;
  }

  bool create_called_ = false;
  net::IsolationInfo isolation_info_;
};

// Contacts a paired device through a new Discovery whose tunnels open on
// `mock_tunnel_server`.
void ContactPairedDevice(MockTunnelServer& mock_tunnel_server) {
  auto [contact_callback, contact_device_stream] =
      FidoDiscoveryBase::EventStream<std::unique_ptr<Pairing>>::New();
  Discovery discovery(
      device::FidoRequestType::kGetAssertion,
      base::BindLambdaForTesting([&]() -> network::mojom::NetworkContext* {
        return &mock_tunnel_server;
      }),
      /*qr_generator_key=*/std::nullopt, std::move(contact_device_stream),
      /*pairing_callback=*/std::nullopt,
      /*invalidated_pairing_callback=*/std::nullopt,
      /*event_callback=*/std::nullopt, /*must_support_ctap=*/true);

  auto pairing = std::make_unique<Pairing>();
  pairing->contact_id = {1, 2, 3, 4};
  pairing->id = {5, 6, 7, 8};
  pairing->secret = std::vector<uint8_t>(32, 9);
  contact_callback.Run(std::move(pairing));
}

std::array<uint8_t, kP256X962Length> PublicKeyFromSeed(
    base::span<const uint8_t, kQRSeedSize> seed) {
  bssl::UniquePtr<EC_KEY> key = ECKeyFromSeed(seed);
  std::array<uint8_t, kP256X962Length> x962;
  CHECK_EQ(x962.size(),
           EC_POINT_point2oct(EC_KEY_get0_group(key.get()),
                              EC_KEY_get0_public_key(key.get()),
                              POINT_CONVERSION_UNCOMPRESSED, x962.data(),
                              x962.size(), /*ctx=*/nullptr));
  return x962;
}

}  // namespace

class CableV2DiscoveryTest : public ::testing::Test {
 public:
  void SetUp() override {
    mock_tunnel_server_ = std::make_unique<MockTunnelServer>();

    discovery_ = std::make_unique<Discovery>(
        device::FidoRequestType::kGetAssertion,
        base::BindLambdaForTesting([&]() -> network::mojom::NetworkContext* {
          return mock_tunnel_server_.get();
        }),
        qr_generator_key_, /*contact_device_stream=*/nullptr,
        /*pairing_callback=*/std::nullopt,
        /*invalidated_pairing_callback=*/std::nullopt,
        /*event_callback=*/std::nullopt, /*must_support_ctap=*/true);
  }

  void TearDown() override {
    discovery_.reset();
    mock_tunnel_server_.reset();
  }

  Discovery* discovery() { return discovery_.get(); }

  base::test::TaskEnvironment& task_environment() { return task_environment_; }

  MockTunnelServer& mock_tunnel_server() { return *mock_tunnel_server_.get(); }

  const std::array<uint8_t, kQRKeySize>& qr_generator_key() const {
    return qr_generator_key_;
  }

  const std::array<uint8_t, kQRSecretSize>& zero_qr_secret() const {
    return zero_qr_secret_;
  }

  std::array<uint8_t, kAdvertSize> GetV2Advert() {
    CableEidArray plaintext_eid;
    device::cablev2::eid::Components components;
    components.tunnel_server_domain = kTunnelServer;
    components.routing_id = {0};
    crypto::RandBytes(components.nonce);

    plaintext_eid = device::cablev2::eid::FromComponents(components);

    return eid::Encrypt(
        plaintext_eid,
        Derive<kEIDKeySize>(zero_qr_secret_, {},
                            device::cablev2::DerivedValueType::kEIDKey));
  }

  std::array<uint8_t, kAdvertSize> GetNonMatchingV2Advert() {
    CableEidArray plaintext_eid;
    device::cablev2::eid::Components components;
    components.tunnel_server_domain = kTunnelServer;
    components.routing_id = {0};
    crypto::RandBytes(components.nonce);

    plaintext_eid = device::cablev2::eid::FromComponents(components);

    return eid::Encrypt(
        plaintext_eid,
        Derive<kEIDKeySize>(one_qr_secret_, {},
                            device::cablev2::DerivedValueType::kEIDKey));
  }

 private:
  std::unique_ptr<Discovery> discovery_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<MockTunnelServer> mock_tunnel_server_;

  const std::array<uint8_t, kQRKeySize> qr_generator_key_ = {0};
  const std::array<uint8_t, kQRSecretSize> zero_qr_secret_ = {0};
  const std::array<uint8_t, kQRSecretSize> one_qr_secret_ = {1};
};

// Tests discovery without a BLE adapter.
TEST_F(CableV2DiscoveryTest, TestDiscoveryFails) {
  NiceMock<MockFidoDiscoveryObserver> mock_observer;
  EXPECT_CALL(
      mock_observer,
      DiscoveryStarted(discovery(), false, std::vector<FidoAuthenticator*>()));
  EXPECT_CALL(mock_observer, AuthenticatorAdded(_, _)).Times(0);
  discovery()->set_observer(&mock_observer);

  auto mock_adapter = CableMockBluetoothAdapter::MakeNotPresent();
  BluetoothAdapterFactory::SetAdapterForTesting(mock_adapter);
  discovery()->Start();
  task_environment().FastForwardUntilNoTasksRemain();
}

// Tests discovery with a powered-off BLE adapter.  Not calling
// DiscoveryStarted() in the case of a present-but-unpowered adapter leads to a
// deadlock between the discovery and the UI (see crbug.com/1018416).
TEST_F(CableV2DiscoveryTest, TestDiscoveryStartedWithUnpoweredAdapter) {
  NiceMock<MockFidoDiscoveryObserver> mock_observer;
  EXPECT_CALL(
      mock_observer,
      DiscoveryStarted(discovery(), true, std::vector<FidoAuthenticator*>()));
  EXPECT_CALL(mock_observer, AuthenticatorAdded(_, _)).Times(0);
  discovery()->set_observer(&mock_observer);

  auto mock_adapter = CableMockBluetoothAdapter::MakePoweredOff();
  BluetoothAdapterFactory::SetAdapterForTesting(mock_adapter);
  discovery()->Start();
  task_environment().FastForwardUntilNoTasksRemain();
}

// Tests regular successful discovery flow for device.
TEST_F(CableV2DiscoveryTest, TestDiscoveryFindsNewDevice) {
  NiceMock<MockFidoDiscoveryObserver> mock_observer;
  EXPECT_CALL(
      mock_observer,
      DiscoveryStarted(discovery(), true, std::vector<FidoAuthenticator*>()));
  EXPECT_CALL(mock_observer, AuthenticatorAdded(_, _));
  discovery()->set_observer(&mock_observer);

  auto mock_adapter = CableMockBluetoothAdapter::MakePoweredOn();
  mock_adapter->ExpectDiscoveryWithScanCallback(GetV2Advert());

  BluetoothAdapterFactory::SetAdapterForTesting(mock_adapter);
  discovery()->Start();
  task_environment().FastForwardUntilNoTasksRemain();
  EXPECT_TRUE(mock_tunnel_server().create_called_);
  // Network contexts that require a network anonymization key reject a
  // WebSocket with an empty IsolationInfo.
  EXPECT_FALSE(mock_tunnel_server().isolation_info_.IsEmpty());
  EXPECT_TRUE(mock_tunnel_server()
                  .isolation_info_.network_anonymization_key()
                  .IsTransient());
}

// Tests that contacting a paired device opens its tunnel with a transient
// IsolationInfo.
TEST_F(CableV2DiscoveryTest,
       TestContactingPairedDeviceSetsTransientIsolationInfo) {
  ContactPairedDevice(mock_tunnel_server());

  ASSERT_TRUE(mock_tunnel_server().create_called_);
  EXPECT_FALSE(mock_tunnel_server().isolation_info_.IsEmpty());
  EXPECT_TRUE(mock_tunnel_server()
                  .isolation_info_.network_anonymization_key()
                  .IsTransient());
}

// Tests that with kWebAuthnHybridUseFrameNetworkContext disabled, the tunnel
// opens with an empty IsolationInfo, as it does on the system network context.
TEST_F(CableV2DiscoveryTest,
       TestContactingPairedDeviceWithoutFrameNetworkContextFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kWebAuthnHybridUseFrameNetworkContext);

  ContactPairedDevice(mock_tunnel_server());

  ASSERT_TRUE(mock_tunnel_server().create_called_);
  EXPECT_TRUE(mock_tunnel_server().isolation_info_.IsEmpty());
}

#if BUILDFLAG(IS_MAC)

// Tests that the discovery will not attempt to call bluetooth functions like
// IsPowered() if the build is signed and the OS reports an undetermined
// permission status.
TEST_F(CableV2DiscoveryTest, TestDiscoveryDoesNotUseBluetoothIfUnauthorized) {
  fido::mac::ScopedProcessIsSignedOverride scoped_process_is_signed_override(
      fido::mac::CodeSigningState::kSigned);
  NiceMock<MockFidoDiscoveryObserver> mock_observer;
  EXPECT_CALL(
      mock_observer,
      DiscoveryStarted(discovery(), true, std::vector<FidoAuthenticator*>()));
  discovery()->set_observer(&mock_observer);

  auto mock_adapter =
      CableMockBluetoothAdapter::MakeWithUndeterminedPermission();
  EXPECT_CALL(*mock_adapter, IsPowered()).Times(0);
  BluetoothAdapterFactory::SetAdapterForTesting(mock_adapter);
  discovery()->Start();
  task_environment().FastForwardUntilNoTasksRemain();
}

// Tests that the discovery will assume bluetooth permission is granted if the
// build is not signed.
TEST_F(CableV2DiscoveryTest,
       TestDiscoveryAssumesBluetoothAuthorizedIfUnsigned) {
  fido::mac::ScopedProcessIsSignedOverride scoped_process_is_signed_override(
      fido::mac::CodeSigningState::kNotSigned);
  NiceMock<MockFidoDiscoveryObserver> mock_observer;
  EXPECT_CALL(
      mock_observer,
      DiscoveryStarted(discovery(), true, std::vector<FidoAuthenticator*>()));
  EXPECT_CALL(mock_observer, AuthenticatorAdded(_, _));
  discovery()->set_observer(&mock_observer);

  auto mock_adapter =
      CableMockBluetoothAdapter::MakeWithUndeterminedPermission();
  EXPECT_CALL(*mock_adapter, IsPowered())
      .WillRepeatedly(::testing::Return(true));
  mock_adapter->ExpectDiscoveryWithScanCallback(GetV2Advert());

  BluetoothAdapterFactory::SetAdapterForTesting(mock_adapter);
  discovery()->Start();
  task_environment().FastForwardUntilNoTasksRemain();
}

#endif  // BUILDFLAG(IS_MAC)

// Tests a scenario where upon broadcasting advertisement and scanning, client
// discovers a device with an incorrect authenticator EID. Observer::AddDevice()
// must not be called.
TEST_F(CableV2DiscoveryTest, TestDiscoveryFindsIncorrectDevice) {
  NiceMock<MockFidoDiscoveryObserver> mock_observer;
  EXPECT_CALL(mock_observer, AuthenticatorAdded(_, _)).Times(0);
  EXPECT_CALL(mock_observer,
              DiscoveryStarted(discovery(), true, testing::IsEmpty()));
  discovery()->set_observer(&mock_observer);

  auto mock_adapter = CableMockBluetoothAdapter::MakePoweredOn();
  mock_adapter->ExpectDiscoveryWithScanCallback(GetNonMatchingV2Advert());

  BluetoothAdapterFactory::SetAdapterForTesting(mock_adapter);
  discovery()->Start();
  task_environment().FastForwardUntilNoTasksRemain();
}

// Tests that cable discovery resumes after Bluetooth adapter is powered on.
TEST_F(CableV2DiscoveryTest, TestResumeDiscoveryAfterPoweredOn) {
  NiceMock<MockFidoDiscoveryObserver> mock_observer;
  EXPECT_CALL(
      mock_observer,
      DiscoveryStarted(discovery(), true, std::vector<FidoAuthenticator*>()));
  EXPECT_CALL(mock_observer, AuthenticatorAdded(_, _));
  discovery()->set_observer(&mock_observer);

  auto mock_adapter =
      base::MakeRefCounted<::testing::NiceMock<CableMockBluetoothAdapter>>();
  EXPECT_CALL(*mock_adapter, IsPresent())
      .WillRepeatedly(::testing::Return(true));

  // After BluetoothAdapter is powered on, we expect that Cable discovery starts
  // again.
  mock_adapter->ExpectDiscoveryWithScanCallback(GetV2Advert());

  // Wait until error callback for SetPowered() is invoked. Then, simulate
  // Bluetooth adapter power change by invoking
  // MockBluetoothAdapter::NotifyAdapterPoweredChanged().
  {
    base::RunLoop run_loop;
    auto quit = run_loop.QuitClosure();
    EXPECT_CALL(*mock_adapter, IsPowered())
        .WillRepeatedly(::testing::DoAll(ReturnFromAsyncCall(quit),
                                         ::testing::Return(false)));

    BluetoothAdapterFactory::SetAdapterForTesting(mock_adapter);
    discovery()->Start();
    run_loop.Run();
  }

  mock_adapter->NotifyAdapterPoweredChanged(true);
  task_environment().FastForwardUntilNoTasksRemain();
  EXPECT_TRUE(mock_tunnel_server().create_called_);
}

#if BUILDFLAG(IS_CHROMEOS)
// Tests regular successful discovery flow for Cable device on Floss.
TEST_F(CableV2DiscoveryTest, TestDiscoveryFindsNewDeviceFloss) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(floss::features::kFlossEnabled);

  NiceMock<MockFidoDiscoveryObserver> mock_observer;
  EXPECT_CALL(
      mock_observer,
      DiscoveryStarted(discovery(), true, std::vector<FidoAuthenticator*>()));
  EXPECT_CALL(mock_observer, AuthenticatorAdded(_, _));
  discovery()->set_observer(&mock_observer);

  auto mock_adapter = CableMockBluetoothAdapter::MakePoweredOn();
  mock_adapter->ExpectLEScan(GetV2Advert());

  BluetoothAdapterFactory::SetAdapterForTesting(mock_adapter);
  discovery()->Start();
  task_environment().FastForwardUntilNoTasksRemain();
  EXPECT_TRUE(mock_tunnel_server().create_called_);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// Tests that synchronously destroying Discovery inside event_callback_ on a
// QR-code BLE advert match does not cause a use-after-free.
TEST_F(CableV2DiscoveryTest, TestDiscoveryDestroyedInQRAdvertEventCallback) {
  NiceMock<MockFidoDiscoveryObserver> mock_observer;
  std::unique_ptr<Discovery> local_discovery;
  bool event_received = false;

  local_discovery = std::make_unique<Discovery>(
      device::FidoRequestType::kGetAssertion,
      base::BindLambdaForTesting([&]() -> network::mojom::NetworkContext* {
        return &mock_tunnel_server();
      }),
      qr_generator_key(), /*contact_device_stream=*/nullptr,
      /*pairing_callback=*/std::nullopt,
      /*invalidated_pairing_callback=*/std::nullopt,
      base::BindLambdaForTesting([&](Event event) {
        if (event == Event::kBLEAdvertReceived) {
          event_received = true;
          local_discovery.reset();
        }
      }),
      /*must_support_ctap=*/true);

  EXPECT_CALL(mock_observer,
              DiscoveryStarted(local_discovery.get(), true,
                               std::vector<FidoAuthenticator*>()));
  EXPECT_CALL(mock_observer, AuthenticatorAdded(_, _)).Times(0);
  local_discovery->set_observer(&mock_observer);

  auto mock_adapter = CableMockBluetoothAdapter::MakePoweredOn();
  mock_adapter->ExpectDiscoveryWithScanCallback(GetV2Advert());
  BluetoothAdapterFactory::SetAdapterForTesting(mock_adapter);

  local_discovery->Start();
  task_environment().FastForwardUntilNoTasksRemain();

  EXPECT_TRUE(event_received);
  EXPECT_FALSE(local_discovery);
  EXPECT_FALSE(mock_tunnel_server().create_called_);
}

// Tests that synchronously destroying Discovery inside event_callback_ on a
// pending-tunnel BLE advert match does not cause a use-after-free.
TEST_F(CableV2DiscoveryTest,
       TestDiscoveryDestroyedInTunnelAdvertEventCallback) {
  auto mock_adapter = CableMockBluetoothAdapter::MakePoweredOn();
  mock_adapter->ExpectDiscoveryWithScanCallback();
  BluetoothAdapterFactory::SetAdapterForTesting(mock_adapter);

  const std::vector<uint8_t> pairing_secret(32, 7);
  std::optional<std::array<uint8_t, kAdvertSize>> advert_to_send;
  std::unique_ptr<network::mojom::NetworkContext> network_context =
      NewMockTunnelServer(
          base::BindLambdaForTesting(
              [&](base::span<const uint8_t, kTunnelIdSize> tunnel_id,
                  base::span<const uint8_t, kPairingIDSize> pairing_id,
                  base::span<const uint8_t, kClientNonceSize> client_nonce,
                  const std::string& request_type_hint) {
                eid::Components components;
                components.tunnel_server_domain = kTunnelServer;
                components.routing_id = {0};
                crypto::RandBytes(components.nonce);
                const CableEidArray plaintext_eid =
                    eid::FromComponents(components);
                advert_to_send = eid::Encrypt(
                    plaintext_eid,
                    Derive<kEIDKeySize>(pairing_secret, client_nonce,
                                        DerivedValueType::kEIDKey));
              }),
          /*supports_connect_signal=*/false);

  auto [contact_callback, contact_device_stream] =
      FidoDiscoveryBase::EventStream<std::unique_ptr<Pairing>>::New();
  NiceMock<MockFidoDiscoveryObserver> mock_observer;
  std::unique_ptr<Discovery> local_discovery;
  bool event_received = false;

  local_discovery = std::make_unique<Discovery>(
      device::FidoRequestType::kGetAssertion,
      base::BindLambdaForTesting([&]() -> network::mojom::NetworkContext* {
        return network_context.get();
      }),
      /*qr_generator_key=*/std::nullopt, std::move(contact_device_stream),
      /*pairing_callback=*/std::nullopt,
      /*invalidated_pairing_callback=*/std::nullopt,
      base::BindLambdaForTesting([&](Event event) {
        if (event == Event::kBLEAdvertReceived) {
          event_received = true;
          local_discovery.reset();
        }
      }),
      /*must_support_ctap=*/true);

  EXPECT_CALL(mock_observer,
              DiscoveryStarted(local_discovery.get(), true,
                               std::vector<FidoAuthenticator*>()));
  EXPECT_CALL(mock_observer, AuthenticatorAdded(_, _)).Times(0);
  local_discovery->set_observer(&mock_observer);
  local_discovery->Start();
  task_environment().FastForwardUntilNoTasksRemain();

  auto pairing = std::make_unique<Pairing>();
  pairing->tunnel_server_domain = kTunnelServer;
  pairing->contact_id = {1, 2, 3, 4};
  pairing->id = std::vector<uint8_t>(kPairingIDSize, 5);
  pairing->secret = pairing_secret;
  pairing->peer_public_key_x962 =
      PublicKeyFromSeed(std::array<uint8_t, kQRSeedSize>{0});
  contact_callback.Run(std::move(pairing));
  task_environment().FastForwardUntilNoTasksRemain();

  ASSERT_TRUE(advert_to_send.has_value());
  mock_adapter->AddNewTestBluetoothDevice(*advert_to_send);
  task_environment().FastForwardUntilNoTasksRemain();

  EXPECT_TRUE(event_received);
  EXPECT_FALSE(local_discovery);
}

// Tests that synchronously destroying Discovery (and its owned
// FidoTunnelDevice) inside event_callback_ on Event::kPhoneConnected does not
// cause a use-after-free.
TEST_F(CableV2DiscoveryTest,
       TestTunnelDeviceDestroyedInPhoneConnectedEventCallback) {
  auto mock_adapter = CableMockBluetoothAdapter::MakePoweredOn();
  BluetoothAdapterFactory::SetAdapterForTesting(mock_adapter);

  const std::array<uint8_t, kRootSecretSize> root_secret = {0};
  const std::array<uint8_t, kRoutingIdSize> routing_id = {0};
  std::unique_ptr<network::mojom::NetworkContext> network_context;
  std::unique_ptr<authenticator::Transaction> fcm_transaction;

  network_context = NewMockTunnelServer(
      base::BindLambdaForTesting(
          [&](base::span<const uint8_t, kTunnelIdSize> tunnel_id,
              base::span<const uint8_t, kPairingIDSize> pairing_id,
              base::span<const uint8_t, kClientNonceSize> client_nonce,
              const std::string& request_type_hint) {
            base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE,
                base::BindOnce(
                    [](std::unique_ptr<authenticator::Transaction>* out_tx,
                       scoped_refptr<CableMockBluetoothAdapter> adapter,
                       network::mojom::NetworkContext* net_ctx,
                       std::array<uint8_t, kRootSecretSize> root_secret_copy,
                       std::array<uint8_t, kRoutingIdSize> routing_id_copy,
                       std::array<uint8_t, kTunnelIdSize> tunnel_id_copy,
                       std::array<uint8_t, kPairingIDSize> pairing_id_copy,
                       std::array<uint8_t, kClientNonceSize>
                           client_nonce_copy) {
                      *out_tx = authenticator::TransactFromFCM(
                          authenticator::NewMockPlatform(
                              /*ctap2_device=*/nullptr, std::move(adapter),
                              /*observer=*/nullptr),
                          base::BindLambdaForTesting(
                              [net_ctx]() { return net_ctx; }),
                          root_secret_copy, routing_id_copy, tunnel_id_copy,
                          pairing_id_copy, client_nonce_copy,
                          /*contact_id=*/std::nullopt);
                    },
                    base::Unretained(&fcm_transaction), mock_adapter,
                    network_context.get(), root_secret, routing_id,
                    base::ToArray(tunnel_id), base::ToArray(pairing_id),
                    base::ToArray(client_nonce)));
          }),
      /*supports_connect_signal=*/true);

  auto [contact_callback, contact_device_stream] =
      FidoDiscoveryBase::EventStream<std::unique_ptr<Pairing>>::New();
  std::unique_ptr<Discovery> local_discovery;
  bool phone_connected = false;

  local_discovery = std::make_unique<Discovery>(
      device::FidoRequestType::kGetAssertion,
      base::BindLambdaForTesting([&]() -> network::mojom::NetworkContext* {
        return network_context.get();
      }),
      /*qr_generator_key=*/std::nullopt, std::move(contact_device_stream),
      /*pairing_callback=*/std::nullopt,
      /*invalidated_pairing_callback=*/std::nullopt,
      base::BindLambdaForTesting([&](Event event) {
        if (event == Event::kPhoneConnected) {
          phone_connected = true;
          local_discovery.reset();
        }
      }),
      /*must_support_ctap=*/true);

  auto pairing = std::make_unique<Pairing>();
  pairing->tunnel_server_domain = kTunnelServer;
  pairing->contact_id = {1, 2, 3, 4};
  pairing->id = std::vector<uint8_t>(kPairingIDSize, 5);
  pairing->secret = std::vector<uint8_t>(32, 9);
  contact_callback.Run(std::move(pairing));

  task_environment().FastForwardUntilNoTasksRemain();

  EXPECT_TRUE(phone_connected);
  EXPECT_FALSE(local_discovery);
}

// Tests that synchronously destroying Discovery (and its owned
// FidoTunnelDevice) inside event_callback_ on Event::kReady does not crash or
// cause a use-after-free.
TEST_F(CableV2DiscoveryTest, TestTunnelDeviceDestroyedInReadyEventCallback) {
  auto mock_adapter = CableMockBluetoothAdapter::MakePoweredOn();
  mock_adapter->ExpectDiscoveryWithScanCallback();
  BluetoothAdapterFactory::SetAdapterForTesting(mock_adapter);

  std::unique_ptr<network::mojom::NetworkContext> network_context =
      NewMockTunnelServer(/*contact_callback=*/std::nullopt);

  const std::array<uint8_t, kP256X962Length> peer_identity_x962 =
      PublicKeyFromSeed(std::array<uint8_t, kQRSeedSize>{0});

  NiceMock<MockFidoDiscoveryObserver> mock_observer;
  std::unique_ptr<Discovery> local_discovery;
  bool ready_received = false;

  local_discovery = std::make_unique<Discovery>(
      device::FidoRequestType::kGetAssertion,
      base::BindLambdaForTesting([&]() -> network::mojom::NetworkContext* {
        return network_context.get();
      }),
      qr_generator_key(), /*contact_device_stream=*/nullptr,
      /*pairing_callback=*/std::nullopt,
      /*invalidated_pairing_callback=*/std::nullopt,
      base::BindLambdaForTesting([&](Event event) {
        if (event == Event::kReady) {
          ready_received = true;
          local_discovery.reset();
        }
      }),
      /*must_support_ctap=*/false);

  local_discovery->set_observer(&mock_observer);
  local_discovery->Start();
  task_environment().FastForwardUntilNoTasksRemain();

  std::unique_ptr<authenticator::Transaction> peer_transaction =
      authenticator::TransactDigitalIdentityFromQRCodeForTesting(
          authenticator::NewMockPlatform(/*ctap2_device=*/nullptr, mock_adapter,
                                         /*observer=*/nullptr),
          base::BindLambdaForTesting([&]() -> network::mojom::NetworkContext* {
            return network_context.get();
          }),
          zero_qr_secret(), peer_identity_x962, PayloadType::kJSON, {});

  task_environment().FastForwardUntilNoTasksRemain();

  EXPECT_TRUE(ready_received);
  EXPECT_FALSE(local_discovery);
  EXPECT_EQ(FidoTunnelDevice::GetNumEstablishedConnectionInstancesForTesting(),
            0);
}

// Tests that synchronously destroying Discovery (and its owned
// FidoTunnelDevice) inside invalidated_pairing_callback_ does not cause a
// use-after-free.
TEST_F(CableV2DiscoveryTest,
       TestTunnelDeviceDestroyedInInvalidatedPairingCallback) {
  // NewMockTunnelServer with nullopt contact_callback rejects all
  // /cable/contact requests with HTTP 410 (GONE), triggering
  // pairing_is_invalid.
  std::unique_ptr<network::mojom::NetworkContext> network_context =
      NewMockTunnelServer(/*contact_callback=*/std::nullopt);

  auto [contact_callback, contact_device_stream] =
      FidoDiscoveryBase::EventStream<std::unique_ptr<Pairing>>::New();
  std::unique_ptr<Discovery> local_discovery;
  bool pairing_invalidated = false;

  local_discovery = std::make_unique<Discovery>(
      device::FidoRequestType::kGetAssertion,
      base::BindLambdaForTesting([&]() -> network::mojom::NetworkContext* {
        return network_context.get();
      }),
      /*qr_generator_key=*/std::nullopt, std::move(contact_device_stream),
      /*pairing_callback=*/std::nullopt,
      base::BindLambdaForTesting([&](std::unique_ptr<Pairing> pairing) {
        pairing_invalidated = true;
        local_discovery.reset();
      }),
      /*event_callback=*/std::nullopt, /*must_support_ctap=*/true);

  auto pairing = std::make_unique<Pairing>();
  pairing->tunnel_server_domain = kTunnelServer;
  pairing->contact_id = {1, 2, 3, 4};
  pairing->id = std::vector<uint8_t>(kPairingIDSize, 5);
  pairing->secret = std::vector<uint8_t>(32, 9);
  contact_callback.Run(std::move(pairing));

  task_environment().FastForwardUntilNoTasksRemain();

  EXPECT_TRUE(pairing_invalidated);
  EXPECT_FALSE(local_discovery);
}

// Tests that synchronously destroying Discovery (and its owned
// FidoTunnelDevice) inside pairing_callback_ during post-handshake processing
// does not cause a use-after-free.
TEST_F(CableV2DiscoveryTest, TestTunnelDeviceDestroyedInPairingCallback) {
  auto mock_adapter = CableMockBluetoothAdapter::MakePoweredOn();
  mock_adapter->ExpectDiscoveryWithScanCallback();
  BluetoothAdapterFactory::SetAdapterForTesting(mock_adapter);

  std::unique_ptr<network::mojom::NetworkContext> network_context =
      NewMockTunnelServer(/*contact_callback=*/std::nullopt);

  const std::array<uint8_t, kP256X962Length> peer_identity_x962 =
      PublicKeyFromSeed(std::array<uint8_t, kQRSeedSize>{0});

  NiceMock<MockFidoDiscoveryObserver> mock_observer;
  std::unique_ptr<Discovery> local_discovery;
  bool pairing_received = false;
  bool ready_received = false;

  local_discovery = std::make_unique<Discovery>(
      device::FidoRequestType::kGetAssertion,
      base::BindLambdaForTesting([&]() -> network::mojom::NetworkContext* {
        return network_context.get();
      }),
      qr_generator_key(), /*contact_device_stream=*/nullptr,
      base::BindLambdaForTesting([&](std::unique_ptr<Pairing> pairing) {
        pairing_received = true;
        local_discovery.reset();
      }),
      /*invalidated_pairing_callback=*/std::nullopt,
      base::BindLambdaForTesting([&](Event event) {
        if (event == Event::kReady) {
          ready_received = true;
        }
      }),
      /*must_support_ctap=*/true);

  local_discovery->set_observer(&mock_observer);
  local_discovery->Start();
  task_environment().FastForwardUntilNoTasksRemain();

  std::unique_ptr<authenticator::Transaction> peer_transaction =
      authenticator::NewPostHandshakeLinkingDevice(
          authenticator::NewMockPlatform(/*ctap2_device=*/nullptr, mock_adapter,
                                         /*observer=*/nullptr),
          base::BindLambdaForTesting([&]() -> network::mojom::NetworkContext* {
            return network_context.get();
          }),
          zero_qr_secret(), peer_identity_x962);

  task_environment().FastForwardUntilNoTasksRemain();

  EXPECT_TRUE(pairing_received);
  EXPECT_FALSE(ready_received);
  EXPECT_FALSE(local_discovery);
  EXPECT_EQ(FidoTunnelDevice::GetNumEstablishedConnectionInstancesForTesting(),
            0);
}

}  // namespace device::cablev2
