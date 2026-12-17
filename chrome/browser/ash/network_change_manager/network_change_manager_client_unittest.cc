// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/network_change_manager/network_change_manager_client.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/strings/string_split.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/value_iterators.h"
#include "base/values.h"
#include "chromeos/ash/components/dbus/shill/shill_service_client.h"
#include "chromeos/ash/components/network/network_handler.h"
#include "chromeos/ash/components/network/network_handler_test_helper.h"
#include "chromeos/ash/components/network/network_state.h"
#include "chromeos/ash/components/network/network_state_handler.h"
#include "chromeos/ash/components/network/tether_constants.h"
#include "chromeos/dbus/power/power_manager_client.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/base/network_change_notifier.h"
#include "net/base/network_change_notifier_passive.h"
#include "services/network/public/mojom/network_change_manager.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/cros_system_api/dbus/shill/dbus-constants.h"

namespace ash {

namespace {

const char kDnsServers1[] = "192.168.0.1,192.168.0.2";
const char kDnsServers2[] = "192.168.3.1,192.168.3.2";
const char kIpAddress1[] = "192.168.1.1";
const char kIpAddress2[] = "192.168.1.2";
const char kService1[] = "/service/1";
const char kService2[] = "/service/2";
const char kService3[] = "/service/3";

struct NotifierState {
  net::NetworkChangeNotifier::ConnectionType type;
  net::NetworkChangeNotifier::ConnectionSubtype subtype;
  net::NetworkChangeNotifier::ConnectionCost cost;
  const char* service_path;
  const char* ip_address;
  const char* dns_servers;
};

struct DefaultNetworkState {
  bool is_connected;
  bool is_metered;
  const char* type;
  const char* network_technology;
  const char* service_path;
  const char* ip_address;
  const char* dns_servers;
};

struct NotifierUpdateTestCase {
  const char* test_description;
  NotifierState initial_state;
  DefaultNetworkState default_network_state;
  NotifierState expected_state;
  bool expected_type_changed;
  bool expected_subtype_changed;
  bool expected_ip_changed;
  bool expected_dns_changed;
  bool expected_cost_changed;
};

class LocalConnectionCostObserver
    : public net::NetworkChangeNotifier::ConnectionCostObserver {
 public:
  LocalConnectionCostObserver() {
    net::NetworkChangeNotifier::AddConnectionCostObserver(this);
  }
  ~LocalConnectionCostObserver() override {
    net::NetworkChangeNotifier::RemoveConnectionCostObserver(this);
  }

  void OnConnectionCostChanged(
      net::NetworkChangeNotifier::ConnectionCost cost) override {
    costs_.SetValue(cost);
  }

  net::NetworkChangeNotifier::ConnectionCost Take() { return costs_.Take(); }

  bool IsReady() const { return costs_.IsReady(); }

 private:
  base::test::TestFuture<net::NetworkChangeNotifier::ConnectionCost> costs_{
      base::test::TestFutureMode::kQueue};
};

class FakeNetworkChangeManager : public network::mojom::NetworkChangeManager {
 public:
  struct Event {
    bool connection_type_changed = false;
    net::NetworkChangeNotifier::ConnectionType connection_type =
        net::NetworkChangeNotifier::CONNECTION_UNKNOWN;
    std::optional<net::NetworkChangeNotifier::ConnectionCost> connection_cost;

    bool operator==(const Event&) const = default;
  };

  void Bind(
      mojo::PendingReceiver<network::mojom::NetworkChangeManager> receiver) {
    ++bind_count_;
    receiver_.reset();
    receiver_.Bind(std::move(receiver));
  }

  void ResetReceiver() { receiver_.reset(); }

  void FlushForTesting() {
    if (receiver_.is_bound()) {
      receiver_.FlushForTesting();
    }
  }

  Event TakeEvent() { return events_.Take(); }
  bool IsReady() const { return events_.IsReady(); }
  void ClearEvents() { events_.Clear(); }

  void RequestNotifications(
      mojo::PendingRemote<network::mojom::NetworkChangeManagerClient>
          client_remote) override {}

  void OnNetworkChanged(
      bool dns_changed,
      network::mojom::IPAddressChangeType ip_address_change_type,
      bool connection_type_changed,
      net::NetworkChangeNotifier::ConnectionType new_connection_type,
      bool connection_subtype_changed,
      network::mojom::ConnectionSubtype new_connection_subtype,
      std::optional<net::NetworkChangeNotifier::ConnectionCost>
          new_connection_cost) override {
    if (connection_type_changed || new_connection_cost.has_value()) {
      events_.SetValue({.connection_type_changed = connection_type_changed,
                        .connection_type = new_connection_type,
                        .connection_cost = new_connection_cost});
    }
  }

  size_t bind_count() const { return bind_count_; }

 private:
  mojo::Receiver<network::mojom::NetworkChangeManager> receiver_{this};
  size_t bind_count_ = 0;
  base::test::TestFuture<Event> events_{base::test::TestFutureMode::kQueue};
};

}  // namespace

using net::NetworkChangeNotifier;

TEST(NetworkChangeManagerClientTest, ConnectionTypeFromShill) {
  struct TypeMapping {
    const char* shill_type;
    const char* technology;
    NetworkChangeNotifier::ConnectionType connection_type;
  };
  TypeMapping type_mappings[] = {
      {shill::kTypeEthernet, "", NetworkChangeNotifier::CONNECTION_ETHERNET},
      {shill::kTypeWifi, "", NetworkChangeNotifier::CONNECTION_WIFI},
      {"unknown type", "unknown technology",
       NetworkChangeNotifier::CONNECTION_UNKNOWN},
      {shill::kTypeCellular, shill::kNetworkTechnology1Xrtt,
       NetworkChangeNotifier::CONNECTION_2G},
      {shill::kTypeCellular, shill::kNetworkTechnologyGprs,
       NetworkChangeNotifier::CONNECTION_2G},
      {shill::kTypeCellular, shill::kNetworkTechnologyEdge,
       NetworkChangeNotifier::CONNECTION_2G},
      {shill::kTypeCellular, shill::kNetworkTechnologyEvdo,
       NetworkChangeNotifier::CONNECTION_3G},
      {shill::kTypeCellular, shill::kNetworkTechnologyGsm,
       NetworkChangeNotifier::CONNECTION_3G},
      {shill::kTypeCellular, shill::kNetworkTechnologyUmts,
       NetworkChangeNotifier::CONNECTION_3G},
      {shill::kTypeCellular, shill::kNetworkTechnologyHspa,
       NetworkChangeNotifier::CONNECTION_3G},
      {shill::kTypeCellular, shill::kNetworkTechnologyHspaPlus,
       NetworkChangeNotifier::CONNECTION_4G},
      {shill::kTypeCellular, shill::kNetworkTechnologyLte,
       NetworkChangeNotifier::CONNECTION_4G},
      {shill::kTypeCellular, shill::kNetworkTechnologyLteAdvanced,
       NetworkChangeNotifier::CONNECTION_4G},
      {shill::kTypeCellular, shill::kNetworkTechnology5gNr,
       NetworkChangeNotifier::CONNECTION_5G},
      {shill::kTypeCellular, "unknown technology",
       NetworkChangeNotifier::CONNECTION_2G}};

  for (const TypeMapping& mapping : type_mappings) {
    NetworkChangeNotifier::ConnectionType type =
        NetworkChangeManagerClient::ConnectionTypeFromShill(mapping.shill_type,
                                                            mapping.technology);
    EXPECT_EQ(mapping.connection_type, type);
  }
}

TEST(NetworkChangeManagerClientTest,
     NetworkChangeNotifierConnectionTypeUpdated) {
  // Create a NetworkChangeNotifier with a non-NONE connection type.
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<net::NetworkChangeNotifierPassive> network_change_notifier(
      static_cast<net::NetworkChangeNotifierPassive*>(
          net::NetworkChangeNotifier::CreateIfNeeded().release()));
  network_change_notifier->OnConnectionChanged(
      net::NetworkChangeNotifier::CONNECTION_UNKNOWN,
      net::NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  EXPECT_EQ(net::NetworkChangeNotifier::CONNECTION_UNKNOWN,
            net::NetworkChangeNotifier::GetConnectionType());

  // Initialize DBus clients and clear services so NetworkHandler thinks we're
  // offline.
  chromeos::PowerManagerClient::InitializeFake();
  std::unique_ptr<NetworkHandlerTestHelper> network_handler_test_helper =
      std::make_unique<NetworkHandlerTestHelper>();
  network_handler_test_helper->service_test()->ClearServices();

  auto client = std::make_unique<NetworkChangeManagerClient>(
      network_change_notifier.get());

  // NetworkChangeManagerClient should have read the network state from DBus
  // and notified NetworkChangeNotifier that we're offline.
  EXPECT_EQ(net::NetworkChangeNotifier::CONNECTION_NONE,
            client->connection_type_);
  EXPECT_EQ(net::NetworkChangeNotifier::CONNECTION_NONE,
            net::NetworkChangeNotifier::GetConnectionType());

  client.reset();
  network_handler_test_helper.reset();
  chromeos::PowerManagerClient::Shutdown();
}

class NetworkChangeManagerClientUpdateTest : public testing::Test {
 public:
  NetworkChangeManagerClientUpdateTest(
      const NetworkChangeManagerClientUpdateTest&) = delete;
  NetworkChangeManagerClientUpdateTest& operator=(
      const NetworkChangeManagerClientUpdateTest&) = delete;

 protected:
  NetworkChangeManagerClientUpdateTest() : default_network_("") {}
  ~NetworkChangeManagerClientUpdateTest() override = default;

  void SetUp() override {
    network_change_notifier_ = net::NetworkChangeNotifier::CreateIfNeeded();
    chromeos::PowerManagerClient::InitializeFake();
    network_handler_test_helper_ = std::make_unique<NetworkHandlerTestHelper>();
    // Drain startup Shill tasks and clear default fake services so background
    // DefaultNetworkChanged notifications do not race with manual test calls.
    network_handler_test_helper_->ClearServices();
    proxy_ = std::make_unique<NetworkChangeManagerClient>(
        static_cast<net::NetworkChangeNotifierPassive*>(
            network_change_notifier_.get()));
  }

  void TearDown() override {
    proxy_.reset();
    fake_network_change_manager_.ResetReceiver();
    network_handler_test_helper_.reset();
    chromeos::PowerManagerClient::Shutdown();
    network_change_notifier_.reset();
  }

  void SetNotifierState(const NotifierState& notifier_state) {
    proxy_->connection_type_ = notifier_state.type;
    proxy_->connection_subtype_ = notifier_state.subtype;
    proxy_->connection_cost_ = notifier_state.cost;
    proxy_->service_path_ = notifier_state.service_path;
    proxy_->ip_address_ = notifier_state.ip_address;
    proxy_->dns_servers_ = notifier_state.dns_servers;
  }

  void VerifyNotifierState(const NotifierState& notifier_state) {
    EXPECT_EQ(notifier_state.type, proxy_->connection_type_);
    EXPECT_EQ(notifier_state.subtype, proxy_->connection_subtype_);
    EXPECT_EQ(notifier_state.cost, proxy_->connection_cost_);
    EXPECT_EQ(notifier_state.service_path, proxy_->service_path_);
    EXPECT_EQ(notifier_state.ip_address, proxy_->ip_address_);
    EXPECT_EQ(notifier_state.dns_servers, proxy_->dns_servers_);
  }

  // Sets the default network state used for notifier updates.
  void SetDefaultNetworkState(
      const DefaultNetworkState& default_network_state) {
    default_network_.set_visible(true);
    default_network_.set_connection_state_for_testing(
        default_network_state.is_connected ? shill::kStateOnline
                                           : shill::kStateConfiguration);
    default_network_.set_type_for_testing(default_network_state.type);
    default_network_.set_network_technology_for_testing(
        default_network_state.network_technology);
    default_network_.set_path_for_testing(default_network_state.service_path);
    default_network_.PropertyChanged(
        shill::kMeteredProperty, base::Value(default_network_state.is_metered));
    base::DictValue ipv4_properties;
    ipv4_properties.Set(shill::kAddressProperty,
                        base::Value(default_network_state.ip_address));
    std::vector<std::string> dns_servers =
        base::SplitString(default_network_state.dns_servers, ",",
                          base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
    base::ListValue dns_servers_value;
    for (const std::string& server : dns_servers)
      dns_servers_value.Append(server);

    ipv4_properties.Set(shill::kNameServersProperty,
                        std::move(dns_servers_value));
    default_network_.IPConfigPropertiesChanged(std::move(ipv4_properties));
  }

  // Process an default network update based on the state of |default_network_|.
  void ProcessDefaultNetworkUpdate(bool* dns_changed,
                                   bool* ip_changed,
                                   bool* type_changed,
                                   bool* subtype_changed,
                                   bool* cost_changed) {
    proxy_->UpdateState(&default_network_, dns_changed, ip_changed,
                        type_changed, subtype_changed, cost_changed);
  }

  void BindFakeNetworkChangeManager() {
    proxy_->connect_to_network_change_manager_for_testing_ =
        base::BindRepeating(&FakeNetworkChangeManager::Bind,
                            base::Unretained(&fake_network_change_manager_));
    proxy_->ConnectToNetworkChangeManager();
  }

  void FlushMainThread() {
    base::RunLoop loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, loop.QuitClosure());
    loop.Run();
  }

  NetworkState* default_network() { return &default_network_; }
  NetworkChangeManagerClient* client() { return proxy_.get(); }
  NetworkHandlerTestHelper* network_handler_test_helper() {
    return network_handler_test_helper_.get();
  }
  FakeNetworkChangeManager& fake_network_change_manager() {
    return fake_network_change_manager_;
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<NetworkHandlerTestHelper> network_handler_test_helper_;
  NetworkState default_network_;
  std::unique_ptr<net::NetworkChangeNotifier> network_change_notifier_;
  FakeNetworkChangeManager fake_network_change_manager_;
  std::unique_ptr<NetworkChangeManagerClient> proxy_;
};

NotifierUpdateTestCase test_cases[] = {
    {"Online -> Offline",
     {NetworkChangeNotifier::CONNECTION_ETHERNET,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService1, kIpAddress1,
      kDnsServers1},
     {false, false, shill::kTypeEthernet, "", kService1, "", ""},
     {NetworkChangeNotifier::CONNECTION_NONE,
      NetworkChangeNotifier::SUBTYPE_NONE,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN, "", "", ""},
     true,
     true,
     true,
     true,
     true},
    {"Offline -> Offline",
     {NetworkChangeNotifier::CONNECTION_NONE,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN, "", "", ""},
     {false, false, shill::kTypeEthernet, "", kService1, kIpAddress1,
      kDnsServers1},
     {NetworkChangeNotifier::CONNECTION_NONE,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN, "", "", ""},
     false,
     false,
     false,
     false,
     false},
    {"Offline -> Online",
     {NetworkChangeNotifier::CONNECTION_NONE,
      NetworkChangeNotifier::SUBTYPE_NONE,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN, "", "", ""},
     {true, false, shill::kTypeEthernet, "", kService1, kIpAddress1,
      kDnsServers1},
     {NetworkChangeNotifier::CONNECTION_ETHERNET,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService1, kIpAddress1,
      kDnsServers1},
     true,
     true,
     true,
     true,
     true},
    {"Online -> Online (new default service, different connection type)",
     {NetworkChangeNotifier::CONNECTION_ETHERNET,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService1, kIpAddress1,
      kDnsServers1},
     {true, false, shill::kTypeWifi, "", kService2, kIpAddress1, kDnsServers1},
     {NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService2, kIpAddress1,
      kDnsServers1},
     true,
     false,
     true,
     true,
     false},
    {"Online -> Online (new default service, same connection type)",
     {NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService2, kIpAddress1,
      kDnsServers1},
     {true, false, shill::kTypeWifi, "", kService3, kIpAddress1, kDnsServers1},
     {NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService3, kIpAddress1,
      kDnsServers1},
     false,
     false,
     true,
     true,
     false},
    {"Online -> Online (same default service, first IP address update)",
     {NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService3, "",
      kDnsServers1},
     {true, false, shill::kTypeWifi, "", kService3, kIpAddress2, kDnsServers1},
     {NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService3, kIpAddress2,
      kDnsServers1},
     false,
     false,
     false,
     false,
     false},
    {"Online -> Online (same default service, new IP address, same DNS)",
     {NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService3, kIpAddress1,
      kDnsServers1},
     {true, false, shill::kTypeWifi, "", kService3, kIpAddress2, kDnsServers1},
     {NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService3, kIpAddress2,
      kDnsServers1},
     false,
     false,
     true,
     false,
     false},
    {"Online -> Online (same default service, same IP address, new DNS)",
     {NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService3, kIpAddress2,
      kDnsServers1},
     {true, false, shill::kTypeWifi, "", kService3, kIpAddress2, kDnsServers2},
     {NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService3, kIpAddress2,
      kDnsServers2},
     false,
     false,
     false,
     true,
     false},
    {"Online -> Online (change of technology but not connection type)",
     {NetworkChangeNotifier::CONNECTION_3G,
      NetworkChangeNotifier::SUBTYPE_EVDO_REV_0,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService3, kIpAddress2,
      kDnsServers1},
     {true, false, shill::kTypeCellular, shill::kNetworkTechnologyHspa,
      kService3, kIpAddress2, kDnsServers1},
     {NetworkChangeNotifier::CONNECTION_3G, NetworkChangeNotifier::SUBTYPE_HSPA,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService3, kIpAddress2,
      kDnsServers1},
     false,
     true,
     false,
     false,
     false},
    {"Online -> Online (change of technology and connection type)",
     {NetworkChangeNotifier::CONNECTION_3G,
      NetworkChangeNotifier::SUBTYPE_EVDO_REV_0,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService3, kIpAddress2,
      kDnsServers1},
     {true, false, shill::kTypeCellular, shill::kNetworkTechnologyLte,
      kService3, kIpAddress2, kDnsServers1},
     {NetworkChangeNotifier::CONNECTION_4G, NetworkChangeNotifier::SUBTYPE_LTE,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService3, kIpAddress2,
      kDnsServers1},
     true,
     true,
     false,
     false,
     false},
    {"Online -> Online (metered property enabled)",
     {NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED, kService3, kIpAddress2,
      kDnsServers1},
     {true, true, shill::kTypeWifi, "", kService3, kIpAddress2, kDnsServers1},
     {NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_METERED, kService3, kIpAddress2,
      kDnsServers1},
     false,
     false,
     false,
     false,
     true},
    {"Online -> Offline (from metered network)",
     {NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_METERED, kService3, kIpAddress2,
      kDnsServers1},
     {false, true, shill::kTypeWifi, "", kService3, "", ""},
     {NetworkChangeNotifier::CONNECTION_NONE,
      NetworkChangeNotifier::SUBTYPE_NONE,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN, "", "", ""},
     true,
     true,
     true,
     true,
     true},
    {"Offline -> Online (Tether treated as metered)",
     {NetworkChangeNotifier::CONNECTION_NONE,
      NetworkChangeNotifier::SUBTYPE_NONE,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN, "", "", ""},
     {true, false, kTypeTether, "", kService1, kIpAddress1, kDnsServers1},
     {NetworkChangeNotifier::CONNECTION_UNKNOWN,
      NetworkChangeNotifier::SUBTYPE_UNKNOWN,
      NetworkChangeNotifier::CONNECTION_COST_METERED, kService1, kIpAddress1,
      kDnsServers1},
     true,
     true,
     true,
     true,
     true}};

TEST_F(NetworkChangeManagerClientUpdateTest, UpdateDefaultNetwork) {
  for (const NotifierUpdateTestCase& test_case : test_cases) {
    SCOPED_TRACE(test_case.test_description);
    SetNotifierState(test_case.initial_state);
    SetDefaultNetworkState(test_case.default_network_state);
    bool dns_changed = false, ip_changed = false, type_changed = false,
         subtype_changed = false, cost_changed = false;
    ProcessDefaultNetworkUpdate(&dns_changed, &ip_changed, &type_changed,
                                &subtype_changed, &cost_changed);
    VerifyNotifierState(test_case.expected_state);
    EXPECT_EQ(test_case.expected_dns_changed, dns_changed);
    EXPECT_EQ(test_case.expected_ip_changed, ip_changed);
    EXPECT_EQ(test_case.expected_type_changed, type_changed);
    EXPECT_EQ(test_case.expected_subtype_changed, subtype_changed);
    EXPECT_EQ(test_case.expected_cost_changed, cost_changed);
  }
}

TEST_F(NetworkChangeManagerClientUpdateTest,
       DefaultNetworkChangedForwardsConnectionCost) {
  SetNotifierState({NetworkChangeNotifier::CONNECTION_NONE,
                    NetworkChangeNotifier::SUBTYPE_NONE,
                    NetworkChangeNotifier::CONNECTION_COST_UNKNOWN, "", "",
                    ""});
  BindFakeNetworkChangeManager();
  LocalConnectionCostObserver cost_observer;

  // Offline -> metered Wi-Fi forwards WIFI and METERED atomically.
  SetDefaultNetworkState(
      {true, true, shill::kTypeWifi, "", kService1, kIpAddress1, kDnsServers1});
  client()->DefaultNetworkChanged(default_network());

  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = true,
          .connection_type = NetworkChangeNotifier::CONNECTION_WIFI,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_METERED}),
      fake_network_change_manager().TakeEvent());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            cost_observer.Take());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Metered Wi-Fi -> offline sends CONNECTION_NONE and UNKNOWN atomically, and
  // resets the local notifier's effective cost to UNMETERED.
  client()->DefaultNetworkChanged(nullptr);

  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = true,
          .connection_type = NetworkChangeNotifier::CONNECTION_NONE,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_UNKNOWN}),
      fake_network_change_manager().TakeEvent());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            cost_observer.Take());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Offline -> metered cellular sends CONNECTION_4G and METERED atomically.
  SetDefaultNetworkState({true, true, shill::kTypeCellular,
                          shill::kNetworkTechnologyLte, kService2, kIpAddress2,
                          kDnsServers2});
  client()->DefaultNetworkChanged(default_network());

  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = true,
          .connection_type = NetworkChangeNotifier::CONNECTION_4G,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_METERED}),
      fake_network_change_manager().TakeEvent());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            cost_observer.Take());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Metered cellular -> offline sends CONNECTION_NONE and UNKNOWN atomically,
  // resetting the local notifier's effective cost to UNMETERED.
  client()->DefaultNetworkChanged(nullptr);

  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = true,
          .connection_type = NetworkChangeNotifier::CONNECTION_NONE,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_UNKNOWN}),
      fake_network_change_manager().TakeEvent());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            cost_observer.Take());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  fake_network_change_manager().FlushForTesting();
  FlushMainThread();
  EXPECT_FALSE(cost_observer.IsReady());
  EXPECT_FALSE(fake_network_change_manager().IsReady());
}

TEST_F(NetworkChangeManagerClientUpdateTest,
       UnmeteredCellularTransitionsAvoidSpuriousMeteredNotification) {
  SetNotifierState({NetworkChangeNotifier::CONNECTION_NONE,
                    NetworkChangeNotifier::SUBTYPE_NONE,
                    NetworkChangeNotifier::CONNECTION_COST_UNKNOWN, "", "",
                    ""});
  BindFakeNetworkChangeManager();
  LocalConnectionCostObserver cost_observer;

  // Offline -> unmetered cellular updates type and UNMETERED atomically so no
  // spurious METERED transition is emitted locally.
  SetDefaultNetworkState({true, false, shill::kTypeCellular,
                          shill::kNetworkTechnologyLte, kService1, kIpAddress1,
                          kDnsServers1});
  client()->DefaultNetworkChanged(default_network());

  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = true,
          .connection_type = NetworkChangeNotifier::CONNECTION_4G,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_UNMETERED}),
      fake_network_change_manager().TakeEvent());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Unmetered cellular -> offline updates NONE and UNKNOWN atomically so no
  // spurious METERED transition is emitted while disconnecting.
  client()->DefaultNetworkChanged(nullptr);

  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = true,
          .connection_type = NetworkChangeNotifier::CONNECTION_NONE,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_UNKNOWN}),
      fake_network_change_manager().TakeEvent());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  fake_network_change_manager().FlushForTesting();
  FlushMainThread();
  EXPECT_FALSE(cost_observer.IsReady());
  EXPECT_FALSE(fake_network_change_manager().IsReady());
}

TEST_F(NetworkChangeManagerClientUpdateTest,
       TetherDefaultNetworkTreatedAsMetered) {
  SetNotifierState({NetworkChangeNotifier::CONNECTION_NONE,
                    NetworkChangeNotifier::SUBTYPE_NONE,
                    NetworkChangeNotifier::CONNECTION_COST_UNKNOWN, "", "",
                    ""});
  BindFakeNetworkChangeManager();
  LocalConnectionCostObserver cost_observer;

  SetDefaultNetworkState(
      {true, false, kTypeTether, "", kService1, kIpAddress1, kDnsServers1});
  client()->DefaultNetworkChanged(default_network());

  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = true,
          .connection_type = NetworkChangeNotifier::CONNECTION_UNKNOWN,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_METERED}),
      fake_network_change_manager().TakeEvent());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            cost_observer.Take());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            NetworkChangeNotifier::GetConnectionCost());

  client()->DefaultNetworkChanged(nullptr);

  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = true,
          .connection_type = NetworkChangeNotifier::CONNECTION_NONE,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_UNKNOWN}),
      fake_network_change_manager().TakeEvent());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            cost_observer.Take());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  fake_network_change_manager().FlushForTesting();
  FlushMainThread();
  EXPECT_FALSE(cost_observer.IsReady());
  EXPECT_FALSE(fake_network_change_manager().IsReady());
}

TEST_F(NetworkChangeManagerClientUpdateTest,
       ShillMeteredPropertyAndDisconnectFollowNetworkStateHandlerSequencing) {
  SetNotifierState({NetworkChangeNotifier::CONNECTION_NONE,
                    NetworkChangeNotifier::SUBTYPE_NONE,
                    NetworkChangeNotifier::CONNECTION_COST_UNKNOWN, "", "",
                    ""});
  BindFakeNetworkChangeManager();
  LocalConnectionCostObserver cost_observer;

  ShillServiceClient::TestInterface* service_test =
      network_handler_test_helper()->service_test();
  service_test->AddService(kService1, "wifi_guid_1", "wifi1", shill::kTypeWifi,
                           shill::kStateOnline, /*visible=*/true);
  service_test->AddService(kService2, "wifi_guid_2", "wifi2", shill::kTypeWifi,
                           shill::kStateOnline, /*visible=*/true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    const NetworkStateHandler* handler =
        NetworkHandler::Get()->network_state_handler();
    const NetworkState* default_net = handler->DefaultNetwork();
    const NetworkState* second_net = handler->GetNetworkState(kService2);
    return default_net && default_net->path() == kService1 && second_net &&
           second_net->IsConnectedState();
  }));

  fake_network_change_manager().FlushForTesting();
  fake_network_change_manager().ClearEvents();
  FlushMainThread();
  EXPECT_FALSE(cost_observer.IsReady());

  // Changing `kMeteredProperty` on a non-default service does not trigger cost
  // notifications.
  service_test->SetServiceProperty(kService2, shill::kMeteredProperty,
                                   base::Value(true));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    const NetworkState* second_net =
        NetworkHandler::Get()->network_state_handler()->GetNetworkState(
            kService2);
    return second_net && second_net->metered();
  }));
  fake_network_change_manager().FlushForTesting();
  FlushMainThread();
  EXPECT_FALSE(cost_observer.IsReady());
  EXPECT_FALSE(fake_network_change_manager().IsReady());

  // Toggling `kMeteredProperty` on the default service updates cost via
  // NetworkStateHandler::DefaultNetworkChanged().
  service_test->SetServiceProperty(kService1, shill::kMeteredProperty,
                                   base::Value(true));
  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = false,
          .connection_type = NetworkChangeNotifier::CONNECTION_WIFI,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_METERED}),
      fake_network_change_manager().TakeEvent());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            cost_observer.Take());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            NetworkChangeNotifier::GetConnectionCost());

  service_test->SetServiceProperty(kService1, shill::kMeteredProperty,
                                   base::Value(false));
  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = false,
          .connection_type = NetworkChangeNotifier::CONNECTION_WIFI,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_UNMETERED}),
      fake_network_change_manager().TakeEvent());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            cost_observer.Take());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Disconnecting a metered default service sends CONNECTION_NONE and UNKNOWN
  // atomically once NetworkStateHandler updates default network state.
  service_test->SetServiceProperty(kService1, shill::kMeteredProperty,
                                   base::Value(true));
  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = false,
          .connection_type = NetworkChangeNotifier::CONNECTION_WIFI,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_METERED}),
      fake_network_change_manager().TakeEvent());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            cost_observer.Take());

  service_test->RemoveService(kService2);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !NetworkHandler::Get()->network_state_handler()->GetNetworkState(
        kService2);
  }));
  fake_network_change_manager().FlushForTesting();
  fake_network_change_manager().ClearEvents();

  service_test->SetServiceProperty(kService1, shill::kStateProperty,
                                   base::Value(shill::kStateIdle));
  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = true,
          .connection_type = NetworkChangeNotifier::CONNECTION_NONE,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_UNKNOWN}),
      fake_network_change_manager().TakeEvent());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            cost_observer.Take());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  fake_network_change_manager().FlushForTesting();
  FlushMainThread();
  EXPECT_FALSE(cost_observer.IsReady());
  EXPECT_FALSE(fake_network_change_manager().IsReady());
}

TEST_F(NetworkChangeManagerClientUpdateTest,
       ReconnectToNetworkChangeManagerResendsConnectionCost) {
  SetNotifierState({NetworkChangeNotifier::CONNECTION_NONE,
                    NetworkChangeNotifier::SUBTYPE_NONE,
                    NetworkChangeNotifier::CONNECTION_COST_UNKNOWN, "", "",
                    ""});
  BindFakeNetworkChangeManager();
  ASSERT_EQ(1u, fake_network_change_manager().bind_count());

  // Unmetered cellular reconnect sends CONNECTION_4G and UNMETERED atomically.
  SetDefaultNetworkState({true, false, shill::kTypeCellular,
                          shill::kNetworkTechnologyLte, kService1, kIpAddress1,
                          kDnsServers1});
  client()->DefaultNetworkChanged(default_network());
  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = true,
          .connection_type = NetworkChangeNotifier::CONNECTION_4G,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_UNMETERED}),
      fake_network_change_manager().TakeEvent());

  fake_network_change_manager().ResetReceiver();
  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = true,
          .connection_type = NetworkChangeNotifier::CONNECTION_4G,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_UNMETERED}),
      fake_network_change_manager().TakeEvent());
  EXPECT_EQ(2u, fake_network_change_manager().bind_count());

  // Metered Wi-Fi reconnect sends CONNECTION_WIFI and METERED atomically.
  SetDefaultNetworkState(
      {true, true, shill::kTypeWifi, "", kService2, kIpAddress2, kDnsServers2});
  client()->DefaultNetworkChanged(default_network());
  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = true,
          .connection_type = NetworkChangeNotifier::CONNECTION_WIFI,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_METERED}),
      fake_network_change_manager().TakeEvent());

  fake_network_change_manager().ResetReceiver();
  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = true,
          .connection_type = NetworkChangeNotifier::CONNECTION_WIFI,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_METERED}),
      fake_network_change_manager().TakeEvent());
  EXPECT_EQ(3u, fake_network_change_manager().bind_count());

  // Offline reconnect sends CONNECTION_NONE and UNKNOWN atomically.
  client()->DefaultNetworkChanged(nullptr);
  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = true,
          .connection_type = NetworkChangeNotifier::CONNECTION_NONE,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_UNKNOWN}),
      fake_network_change_manager().TakeEvent());

  fake_network_change_manager().ResetReceiver();
  EXPECT_EQ(
      (FakeNetworkChangeManager::Event{
          .connection_type_changed = true,
          .connection_type = NetworkChangeNotifier::CONNECTION_NONE,
          .connection_cost = NetworkChangeNotifier::CONNECTION_COST_UNKNOWN}),
      fake_network_change_manager().TakeEvent());
  EXPECT_EQ(4u, fake_network_change_manager().bind_count());
}

}  // namespace ash
