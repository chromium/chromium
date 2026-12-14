// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/network/network_change_manager.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/network_change_notifier.h"
#include "services/network/public/mojom/network_change_manager.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
#include "net/base/network_change_notifier_passive.h"
#include "net/test/test_connection_cost_observer.h"
#endif

namespace network {

namespace {

// Type of notification expected in test.
enum NotificationType {
  // Default value.
  kNone,
  // OnInitialConnectionType() notification.
  INITIAL,
  // OnNetworkChanged() notification.
  kNetworkChanged,
};

class TestNetworkChangeManagerClient
    : public mojom::NetworkChangeManagerClient {
 public:
  explicit TestNetworkChangeManagerClient(
      NetworkChangeManager* network_change_manager)
      : num_network_changed_(0),
        run_loop_(std::make_unique<base::RunLoop>()),
        notification_type_to_wait_(kNone),
        connection_type_(
            net::NetworkChangeNotifier::ConnectionType::CONNECTION_UNKNOWN) {
    mojo::Remote<mojom::NetworkChangeManager> manager;
    network_change_manager->AddReceiver(manager.BindNewPipeAndPassReceiver());

    mojo::PendingRemote<mojom::NetworkChangeManagerClient> client_remote;
    receiver_.Bind(client_remote.InitWithNewPipeAndPassReceiver());
    manager->RequestNotifications(std::move(client_remote));
  }

  TestNetworkChangeManagerClient(const TestNetworkChangeManagerClient&) =
      delete;
  TestNetworkChangeManagerClient& operator=(
      const TestNetworkChangeManagerClient&) = delete;

  ~TestNetworkChangeManagerClient() override {}

  // NetworkChangeManagerClient implementation:
  void OnInitialConnectionType(
      net::NetworkChangeNotifier::ConnectionType type) override {
    connection_type_ = type;
    if (notification_type_to_wait_ == INITIAL)
      run_loop_->Quit();
  }

  void OnNetworkChanged(
      net::NetworkChangeNotifier::ConnectionType type) override {
    num_network_changed_++;
    connection_type_ = type;
    if (notification_type_to_wait_ == kNetworkChanged) {
      run_loop_->Quit();
    }
  }

  // Returns the number of OnNetworkChanged() notifications.
  size_t num_network_changed() const { return num_network_changed_; }

  void WaitForNotification(NotificationType notification_type) {
    notification_type_to_wait_ = notification_type;
    run_loop_->Run();
    run_loop_ = std::make_unique<base::RunLoop>();
  }

  net::NetworkChangeNotifier::ConnectionType connection_type() const {
    return connection_type_;
  }

 private:
  size_t num_network_changed_;
  std::unique_ptr<base::RunLoop> run_loop_;
  NotificationType notification_type_to_wait_;
  net::NetworkChangeNotifier::ConnectionType connection_type_;
  mojo::Receiver<mojom::NetworkChangeManagerClient> receiver_{this};
};

}  // namespace

class NetworkChangeManagerTest : public testing::Test {
 public:
  NetworkChangeManagerTest()
      : network_change_manager_(new NetworkChangeManager(
            net::NetworkChangeNotifier::CreateMockIfNeeded())) {
    network_change_manager_client_ =
        std::make_unique<TestNetworkChangeManagerClient>(
            network_change_manager_.get());
  }

  NetworkChangeManagerTest(const NetworkChangeManagerTest&) = delete;
  NetworkChangeManagerTest& operator=(const NetworkChangeManagerTest&) = delete;

  ~NetworkChangeManagerTest() override {}

  TestNetworkChangeManagerClient* network_change_manager_client() {
    return network_change_manager_client_.get();
  }

  NetworkChangeManager* network_change_manager() const {
    return network_change_manager_.get();
  }

  void SimulateNetworkChange(net::NetworkChangeNotifier::ConnectionType type) {
    net::NetworkChangeNotifier::NotifyObserversOfNetworkChangeForTests(type);
  }

 private:
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<NetworkChangeManager> network_change_manager_;
  std::unique_ptr<TestNetworkChangeManagerClient>
      network_change_manager_client_;
};

TEST_F(NetworkChangeManagerTest, ClientNotified) {
  // Simulate a new network change.
  SimulateNetworkChange(net::NetworkChangeNotifier::CONNECTION_3G);
  network_change_manager_client()->WaitForNotification(kNetworkChanged);
  EXPECT_EQ(net::NetworkChangeNotifier::ConnectionType::CONNECTION_3G,
            network_change_manager_client()->connection_type());
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, network_change_manager_client()->num_network_changed());
}

TEST_F(NetworkChangeManagerTest, OneClientPipeBroken) {
  auto network_change_manager_client2 =
      std::make_unique<TestNetworkChangeManagerClient>(
          network_change_manager());

  // Simulate a network change.
  SimulateNetworkChange(net::NetworkChangeNotifier::CONNECTION_WIFI);

  network_change_manager_client()->WaitForNotification(kNetworkChanged);
  network_change_manager_client2->WaitForNotification(kNetworkChanged);
  EXPECT_EQ(net::NetworkChangeNotifier::ConnectionType::CONNECTION_WIFI,
            network_change_manager_client2->connection_type());
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(2u, network_change_manager()->GetNumClientsForTesting());

  EXPECT_EQ(1u, network_change_manager_client()->num_network_changed());
  EXPECT_EQ(1u, network_change_manager_client2->num_network_changed());
  network_change_manager_client2.reset();

  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, network_change_manager()->GetNumClientsForTesting());

  // Simulate a second network change, and the remaining client should be
  // notified.
  SimulateNetworkChange(net::NetworkChangeNotifier::CONNECTION_2G);

  network_change_manager_client()->WaitForNotification(kNetworkChanged);
  EXPECT_EQ(net::NetworkChangeNotifier::ConnectionType::CONNECTION_2G,
            network_change_manager_client()->connection_type());
  EXPECT_EQ(2u, network_change_manager_client()->num_network_changed());
}

TEST_F(NetworkChangeManagerTest, NewClientReceivesCurrentType) {
  // Simulate a network change.
  SimulateNetworkChange(net::NetworkChangeNotifier::CONNECTION_BLUETOOTH);

  network_change_manager_client()->WaitForNotification(kNetworkChanged);
  EXPECT_EQ(net::NetworkChangeNotifier::ConnectionType::CONNECTION_BLUETOOTH,
            network_change_manager_client()->connection_type());
  base::RunLoop().RunUntilIdle();

  // Register a new client after the network change and it should receive the
  // up-to-date connection type.
  TestNetworkChangeManagerClient network_change_manager_client2(
      network_change_manager());
  network_change_manager_client2.WaitForNotification(INITIAL);
  EXPECT_EQ(net::NetworkChangeNotifier::ConnectionType::CONNECTION_BLUETOOTH,
            network_change_manager_client2.connection_type());
}

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
TEST(NetworkChangeManagerConnectionCostTest, ForwardsConnectionCostOverMojo) {
  base::test::TaskEnvironment task_environment;
  net::NetworkChangeNotifier::DisableForTest disable_for_test;
  NetworkChangeManager network_change_manager(
      std::make_unique<net::NetworkChangeNotifierPassive>(
          net::NetworkChangeNotifier::CONNECTION_WIFI,
          net::NetworkChangeNotifier::SUBTYPE_UNKNOWN));

  net::TestConnectionCostObserver cost_observer;
  net::NetworkChangeNotifier::AddConnectionCostObserver(&cost_observer);

  mojo::Remote<mojom::NetworkChangeManager> manager_remote;
  network_change_manager.AddReceiver(
      manager_remote.BindNewPipeAndPassReceiver());

  auto send_cost = [&](net::NetworkChangeNotifier::ConnectionCost cost) {
    manager_remote->OnNetworkChanged(
        /*dns_changed=*/false,
        mojom::IPAddressChangeType::IP_ADDRESS_CHANGE_NONE,
        /*connection_type_changed=*/false,
        net::NetworkChangeNotifier::CONNECTION_UNKNOWN,
        /*connection_subtype_changed=*/false,
        mojom::ConnectionSubtype::SUBTYPE_UNKNOWN, cost);
  };

  send_cost(net::NetworkChangeNotifier::CONNECTION_COST_METERED);
  cost_observer.WaitForConnectionCostChanged();
  EXPECT_EQ(net::NetworkChangeNotifier::CONNECTION_COST_METERED,
            net::NetworkChangeNotifier::GetConnectionCost());
  EXPECT_EQ(net::NetworkChangeNotifier::CONNECTION_COST_METERED,
            cost_observer.last_cost_changed_input());

  // CONNECTION_COST_UNKNOWN clears the explicit override and falls back to
  // the CONNECTION_WIFI heuristic (UNMETERED).
  send_cost(net::NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  cost_observer.WaitForConnectionCostChanged();
  EXPECT_EQ(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            net::NetworkChangeNotifier::GetConnectionCost());
  EXPECT_EQ(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            cost_observer.last_cost_changed_input());
  EXPECT_EQ(2u, cost_observer.cost_changed_calls());

  send_cost(net::NetworkChangeNotifier::CONNECTION_COST_METERED);
  cost_observer.WaitForConnectionCostChanged();
  EXPECT_EQ(net::NetworkChangeNotifier::CONNECTION_COST_METERED,
            net::NetworkChangeNotifier::GetConnectionCost());
  EXPECT_EQ(3u, cost_observer.cost_changed_calls());

  send_cost(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  cost_observer.WaitForConnectionCostChanged();
  EXPECT_EQ(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            net::NetworkChangeNotifier::GetConnectionCost());
  EXPECT_EQ(4u, cost_observer.cost_changed_calls());

  net::NetworkChangeNotifier::RemoveConnectionCostObserver(&cost_observer);
}

TEST(NetworkChangeManagerConnectionCostTest,
     AtomicConnectionTypeAndCostOverMojo) {
  base::test::TaskEnvironment task_environment;
  net::NetworkChangeNotifier::DisableForTest disable_for_test;
  NetworkChangeManager network_change_manager(
      std::make_unique<net::NetworkChangeNotifierPassive>(
          net::NetworkChangeNotifier::CONNECTION_NONE,
          net::NetworkChangeNotifier::SUBTYPE_NONE));

  net::TestConnectionCostObserver cost_observer;
  net::NetworkChangeNotifier::AddConnectionCostObserver(&cost_observer);

  mojo::Remote<mojom::NetworkChangeManager> manager_remote;
  network_change_manager.AddReceiver(
      manager_remote.BindNewPipeAndPassReceiver());

  auto flush_main_thread = []() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  };

  // Transitioning offline -> unmetered cellular atomically avoids an
  // intermediate cellular fallback METERED notification.
  manager_remote->OnNetworkChanged(
      /*dns_changed=*/false, mojom::IPAddressChangeType::IP_ADDRESS_CHANGE_NONE,
      /*connection_type_changed=*/true,
      net::NetworkChangeNotifier::CONNECTION_4G,
      /*connection_subtype_changed=*/true,
      mojom::ConnectionSubtype::SUBTYPE_LTE,
      net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  manager_remote.FlushForTesting();
  flush_main_thread();
  EXPECT_EQ(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            net::NetworkChangeNotifier::GetConnectionCost());
  EXPECT_EQ(0u, cost_observer.cost_changed_calls());

  // Transitioning unmetered cellular -> offline with UNKNOWN clears the
  // override atomically without exposing cellular fallback METERED.
  manager_remote->OnNetworkChanged(
      /*dns_changed=*/false, mojom::IPAddressChangeType::IP_ADDRESS_CHANGE_NONE,
      /*connection_type_changed=*/true,
      net::NetworkChangeNotifier::CONNECTION_NONE,
      /*connection_subtype_changed=*/true,
      mojom::ConnectionSubtype::SUBTYPE_NONE,
      net::NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  manager_remote.FlushForTesting();
  flush_main_thread();
  EXPECT_EQ(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            net::NetworkChangeNotifier::GetConnectionCost());
  EXPECT_EQ(0u, cost_observer.cost_changed_calls());

  // Transitioning offline -> metered Wi-Fi notifies METERED once.
  manager_remote->OnNetworkChanged(
      /*dns_changed=*/false, mojom::IPAddressChangeType::IP_ADDRESS_CHANGE_NONE,
      /*connection_type_changed=*/true,
      net::NetworkChangeNotifier::CONNECTION_WIFI,
      /*connection_subtype_changed=*/false,
      mojom::ConnectionSubtype::SUBTYPE_UNKNOWN,
      net::NetworkChangeNotifier::CONNECTION_COST_METERED);
  cost_observer.WaitForConnectionCostChanged();
  EXPECT_EQ(net::NetworkChangeNotifier::CONNECTION_COST_METERED,
            net::NetworkChangeNotifier::GetConnectionCost());
  EXPECT_EQ(1u, cost_observer.cost_changed_calls());

  // Switching connection type with std::nullopt leaves the stored explicit
  // cost (METERED) unchanged.
  manager_remote->OnNetworkChanged(
      /*dns_changed=*/false, mojom::IPAddressChangeType::IP_ADDRESS_CHANGE_NONE,
      /*connection_type_changed=*/true,
      net::NetworkChangeNotifier::CONNECTION_ETHERNET,
      /*connection_subtype_changed=*/false,
      mojom::ConnectionSubtype::SUBTYPE_UNKNOWN, std::nullopt);
  manager_remote.FlushForTesting();
  flush_main_thread();
  EXPECT_EQ(net::NetworkChangeNotifier::CONNECTION_COST_METERED,
            net::NetworkChangeNotifier::GetConnectionCost());
  EXPECT_EQ(1u, cost_observer.cost_changed_calls());

  // Passing CONNECTION_COST_UNKNOWN clears the explicit override and falls
  // back to UNMETERED for Ethernet.
  manager_remote->OnNetworkChanged(
      /*dns_changed=*/false, mojom::IPAddressChangeType::IP_ADDRESS_CHANGE_NONE,
      /*connection_type_changed=*/true,
      net::NetworkChangeNotifier::CONNECTION_ETHERNET,
      /*connection_subtype_changed=*/false,
      mojom::ConnectionSubtype::SUBTYPE_UNKNOWN,
      net::NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  cost_observer.WaitForConnectionCostChanged();
  EXPECT_EQ(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            net::NetworkChangeNotifier::GetConnectionCost());
  EXPECT_EQ(2u, cost_observer.cost_changed_calls());

  // With stored cost at UNKNOWN, std::nullopt leaves it UNKNOWN so switching
  // to cellular falls back to METERED and switching back to Wi-Fi restores
  // UNMETERED.
  manager_remote->OnNetworkChanged(
      /*dns_changed=*/false, mojom::IPAddressChangeType::IP_ADDRESS_CHANGE_NONE,
      /*connection_type_changed=*/true,
      net::NetworkChangeNotifier::CONNECTION_4G,
      /*connection_subtype_changed=*/false,
      mojom::ConnectionSubtype::SUBTYPE_UNKNOWN, std::nullopt);
  cost_observer.WaitForConnectionCostChanged();
  EXPECT_EQ(net::NetworkChangeNotifier::CONNECTION_COST_METERED,
            net::NetworkChangeNotifier::GetConnectionCost());
  EXPECT_EQ(3u, cost_observer.cost_changed_calls());

  manager_remote->OnNetworkChanged(
      /*dns_changed=*/false, mojom::IPAddressChangeType::IP_ADDRESS_CHANGE_NONE,
      /*connection_type_changed=*/true,
      net::NetworkChangeNotifier::CONNECTION_WIFI,
      /*connection_subtype_changed=*/false,
      mojom::ConnectionSubtype::SUBTYPE_UNKNOWN, std::nullopt);
  cost_observer.WaitForConnectionCostChanged();
  EXPECT_EQ(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            net::NetworkChangeNotifier::GetConnectionCost());
  EXPECT_EQ(4u, cost_observer.cost_changed_calls());

  net::NetworkChangeNotifier::RemoveConnectionCostObserver(&cost_observer);
}
#endif

}  // namespace network
