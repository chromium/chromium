// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/base/network_change_notifier_passive.h"

#include <optional>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/network_change_notifier.h"
#include "net/dns/dns_config.h"
#include "net/dns/system_dns_config_change_notifier.h"
#include "net/dns/test_dns_config_service.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace net {

class NetworkChangeNotifierPassiveTest : public testing::Test {
 public:
  NetworkChangeNotifierPassiveTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    // Create a SystemDnsConfigChangeNotifier instead of letting
    // NetworkChangeNotifier create a global one, otherwise the global one will
    // hold a TaskRunner handle to |task_environment_| and crash if any
    // subsequent tests use it.
    dns_config_notifier_ = std::make_unique<SystemDnsConfigChangeNotifier>();
    notifier_ = base::WrapUnique(new NetworkChangeNotifierPassive(
        NetworkChangeNotifier::CONNECTION_UNKNOWN,
        NetworkChangeNotifier::SUBTYPE_UNKNOWN, dns_config_notifier_.get()));
    auto dns_config_service = std::make_unique<TestDnsConfigService>();
    dns_config_service_ = dns_config_service.get();
    dns_config_notifier_->SetDnsConfigServiceForTesting(
        std::move(dns_config_service), base::OnceClosure());
  }

  void FastForwardUntilIdle() {
    task_environment_.FastForwardUntilNoTasksRemain();
  }

  NetworkChangeNotifierPassive* notifier() { return notifier_.get(); }
  TestDnsConfigService* dns_config_service() { return dns_config_service_; }

 private:
  base::test::TaskEnvironment task_environment_;
  net::NetworkChangeNotifier::DisableForTest mock_notifier_disabler_;
  std::unique_ptr<SystemDnsConfigChangeNotifier> dns_config_notifier_;
  std::unique_ptr<NetworkChangeNotifierPassive> notifier_;
  raw_ptr<TestDnsConfigService> dns_config_service_;
};

class MockIPAddressObserver : public NetworkChangeNotifier::IPAddressObserver {
 public:
  MOCK_METHOD1(OnIPAddressChanged,
               void(NetworkChangeNotifier::IPAddressChangeType));
};

TEST_F(NetworkChangeNotifierPassiveTest, OnIPAddressChanged) {
  testing::StrictMock<MockIPAddressObserver> observer;
  NetworkChangeNotifier::AddIPAddressObserver(&observer);

  EXPECT_CALL(observer, OnIPAddressChanged(
                            NetworkChangeNotifier::IP_ADDRESS_CHANGE_NORMAL));
  notifier()->OnIPAddressChanged(
      NetworkChangeNotifier::IP_ADDRESS_CHANGE_NORMAL);
  FastForwardUntilIdle();

  NetworkChangeNotifier::RemoveIPAddressObserver(&observer);
}

class MockNetworkChangeObserver
    : public NetworkChangeNotifier::NetworkChangeObserver {
 public:
  MOCK_METHOD1(OnNetworkChanged, void(NetworkChangeNotifier::ConnectionType));
};

TEST_F(NetworkChangeNotifierPassiveTest, OnNetworkChanged) {
  testing::StrictMock<MockNetworkChangeObserver> observer;
  NetworkChangeNotifier::AddNetworkChangeObserver(&observer);

  EXPECT_CALL(observer,
              OnNetworkChanged(NetworkChangeNotifier::CONNECTION_NONE));
  EXPECT_CALL(observer, OnNetworkChanged(NetworkChangeNotifier::CONNECTION_3G));
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_3G,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();

  NetworkChangeNotifier::RemoveNetworkChangeObserver(&observer);
}

class MockMaxBandwidthObserver
    : public NetworkChangeNotifier::MaxBandwidthObserver {
 public:
  MOCK_METHOD2(OnMaxBandwidthChanged,
               void(double, NetworkChangeNotifier::ConnectionType));
};

TEST_F(NetworkChangeNotifierPassiveTest, OnMaxBandwidthChanged) {
  testing::StrictMock<MockMaxBandwidthObserver> observer;
  NetworkChangeNotifier::AddMaxBandwidthObserver(&observer);

  EXPECT_CALL(observer,
              OnMaxBandwidthChanged(3.6, NetworkChangeNotifier::CONNECTION_4G));
  notifier()->OnConnectionSubtypeChanged(NetworkChangeNotifier::CONNECTION_4G,
                                         NetworkChangeNotifier::SUBTYPE_HSPA);
  FastForwardUntilIdle();

  NetworkChangeNotifier::RemoveMaxBandwidthObserver(&observer);
}

class TestDnsObserver : public NetworkChangeNotifier::DNSObserver {
 public:
  void OnDNSChanged() override { dns_changes_++; }

  int dns_changes() const { return dns_changes_; }

 private:
  int dns_changes_ = 0;
};

TEST_F(NetworkChangeNotifierPassiveTest, OnDNSChanged) {
  TestDnsObserver observer;
  NetworkChangeNotifier::AddDNSObserver(&observer);

  FastForwardUntilIdle();
  EXPECT_EQ(0, observer.dns_changes());

  DnsConfig config;
  config.nameservers = {IPEndPoint(IPAddress(1, 2, 3, 4), 233)};

  dns_config_service()->SetConfigForRefresh(config);
  notifier()->OnDNSChanged();
  FastForwardUntilIdle();
  EXPECT_EQ(1, observer.dns_changes());

  config.nameservers.emplace_back(IPAddress(2, 3, 4, 5), 234);
  dns_config_service()->SetConfigForRefresh(config);
  notifier()->OnDNSChanged();
  FastForwardUntilIdle();
  EXPECT_EQ(2, observer.dns_changes());

  config.nameservers.emplace_back(IPAddress(3, 4, 5, 6), 235);
  dns_config_service()->SetConfigForRefresh(config);
  notifier()->OnDNSChanged();
  FastForwardUntilIdle();
  EXPECT_EQ(3, observer.dns_changes());

  NetworkChangeNotifier::RemoveDNSObserver(&observer);
}

class MockConnectionCostObserver
    : public NetworkChangeNotifier::ConnectionCostObserver {
 public:
  MOCK_METHOD(void,
              OnConnectionCostChanged,
              (NetworkChangeNotifier::ConnectionCost),
              (override));
};

TEST_F(NetworkChangeNotifierPassiveTest,
       GetConnectionCostFallsBackWhenUnknown) {
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_UNKNOWN,
            NetworkChangeNotifier::GetConnectionType());
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_4G,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            NetworkChangeNotifier::GetConnectionCost());

  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());
}

TEST_F(NetworkChangeNotifierPassiveTest, OnConnectionCostChanged) {
  testing::StrictMock<MockConnectionCostObserver> observer;
  NetworkChangeNotifier::AddConnectionCostObserver(&observer);

  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();

  // Setting UNMETERED on an already-unmetered connection should not notify.
  notifier()->OnConnectionCostChanged(
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  FastForwardUntilIdle();
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Transitioning to METERED notifies once.
  EXPECT_CALL(observer, OnConnectionCostChanged(
                            NetworkChangeNotifier::CONNECTION_COST_METERED));
  notifier()->OnConnectionCostChanged(
      NetworkChangeNotifier::CONNECTION_COST_METERED);
  FastForwardUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Duplicate METERED notification is suppressed.
  notifier()->OnConnectionCostChanged(
      NetworkChangeNotifier::CONNECTION_COST_METERED);
  FastForwardUntilIdle();

  // Transitioning back to UNMETERED notifies once.
  EXPECT_CALL(observer, OnConnectionCostChanged(
                            NetworkChangeNotifier::CONNECTION_COST_UNMETERED));
  notifier()->OnConnectionCostChanged(
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  FastForwardUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Explicit UNMETERED override takes precedence over cellular fallback until
  // cleared back to CONNECTION_COST_UNKNOWN.
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_4G,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  FastForwardUntilIdle();
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  EXPECT_CALL(observer, OnConnectionCostChanged(
                            NetworkChangeNotifier::CONNECTION_COST_METERED));
  notifier()->OnConnectionCostChanged(
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            NetworkChangeNotifier::GetConnectionCost());

  NetworkChangeNotifier::RemoveConnectionCostObserver(&observer);
}

TEST_F(NetworkChangeNotifierPassiveTest,
       OnConnectionChangedNotifiesFallbackCostChanges) {
  testing::StrictMock<MockConnectionCostObserver> observer;
  NetworkChangeNotifier::AddConnectionCostObserver(&observer);

  // Initial CONNECTION_UNKNOWN falls back to UNMETERED; switching to cellular
  // should notify observers of the fallback cost change to METERED.
  EXPECT_CALL(observer, OnConnectionCostChanged(
                            NetworkChangeNotifier::CONNECTION_COST_METERED));
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_4G,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Switching between cellular types keeps effective cost METERED (no notify).
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_5G,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();

  // Switching back to non-cellular should notify observers of UNMETERED.
  EXPECT_CALL(observer, OnConnectionCostChanged(
                            NetworkChangeNotifier::CONNECTION_COST_UNMETERED));
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Switching between non-cellular types keeps effective cost UNMETERED.
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_NONE,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();

  NetworkChangeNotifier::RemoveConnectionCostObserver(&observer);
}

TEST_F(NetworkChangeNotifierPassiveTest,
       OnConnectionChangedAndCostUnknownTransitions) {
  testing::StrictMock<MockConnectionCostObserver> observer;
  NetworkChangeNotifier::AddConnectionCostObserver(&observer);

  // Start at (CONNECTION_4G, CONNECTION_COST_UNKNOWN) -> effective METERED.
  EXPECT_CALL(observer, OnConnectionCostChanged(
                            NetworkChangeNotifier::CONNECTION_COST_METERED));
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_4G,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Sequence 1: OnConnectionChanged(NONE) precedes
  // OnConnectionCostChanged(UNKNOWN). Observers must be notified once with
  // UNMETERED (neither dropped nor duplicated).
  EXPECT_CALL(observer, OnConnectionCostChanged(
                            NetworkChangeNotifier::CONNECTION_COST_UNMETERED));
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_NONE,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  notifier()->OnConnectionCostChanged(
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Set (CONNECTION_WIFI, CONNECTION_COST_METERED).
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  EXPECT_CALL(observer, OnConnectionCostChanged(
                            NetworkChangeNotifier::CONNECTION_COST_METERED));
  notifier()->OnConnectionCostChanged(
      NetworkChangeNotifier::CONNECTION_COST_METERED);
  FastForwardUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Sequence 2: OnConnectionCostChanged(UNKNOWN) precedes
  // OnConnectionChanged(4G). Clearing the override falls back to WIFI
  // (UNMETERED), and the subsequent cellular type change restores METERED
  // without leaving observers desynced.
  {
    testing::InSequence seq;
    EXPECT_CALL(observer,
                OnConnectionCostChanged(
                    NetworkChangeNotifier::CONNECTION_COST_UNMETERED));
    EXPECT_CALL(observer, OnConnectionCostChanged(
                              NetworkChangeNotifier::CONNECTION_COST_METERED));
  }
  notifier()->OnConnectionCostChanged(
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_4G,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            NetworkChangeNotifier::GetConnectionCost());

  NetworkChangeNotifier::RemoveConnectionCostObserver(&observer);
}

TEST_F(NetworkChangeNotifierPassiveTest, OnConnectionChangedAtomicTypeAndCost) {
  testing::StrictMock<MockConnectionCostObserver> observer;
  NetworkChangeNotifier::AddConnectionCostObserver(&observer);

  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_NONE,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Switching to unmetered cellular atomically must not trigger a cellular
  // fallback METERED notification.
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_4G,
      NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  FastForwardUntilIdle();
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Clearing cost back to UNKNOWN alongside CONNECTION_NONE must not expose
  // cellular fallback METERED.
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_NONE,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Setting metered Wi-Fi atomically notifies METERED once.
  EXPECT_CALL(observer, OnConnectionCostChanged(
                            NetworkChangeNotifier::CONNECTION_COST_METERED));
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::CONNECTION_COST_METERED);
  FastForwardUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Switching to cellular with UNKNOWN clears the explicit override and falls
  // back to cellular METERED with no extra cost notification.
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_4G,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Disconnecting with UNKNOWN restores UNMETERED fallback and notifies once.
  EXPECT_CALL(observer, OnConnectionCostChanged(
                            NetworkChangeNotifier::CONNECTION_COST_UNMETERED));
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_NONE,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  NetworkChangeNotifier::RemoveConnectionCostObserver(&observer);
}

TEST_F(NetworkChangeNotifierPassiveTest,
       OnConnectionChangedNulloptPreservesStoredCost) {
  testing::StrictMock<MockConnectionCostObserver> observer;
  NetworkChangeNotifier::AddConnectionCostObserver(&observer);

  // Set an explicit METERED override on Wi-Fi.
  EXPECT_CALL(observer, OnConnectionCostChanged(
                            NetworkChangeNotifier::CONNECTION_COST_METERED));
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_WIFI,
      NetworkChangeNotifier::CONNECTION_COST_METERED);
  FastForwardUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            NetworkChangeNotifier::GetConnectionCost());

  // std::nullopt leaves the stored explicit METERED cost unchanged across
  // connection type changes.
  notifier()->OnConnectionChanged(NetworkChangeNotifier::CONNECTION_ETHERNET,
                                  std::nullopt);
  FastForwardUntilIdle();
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            NetworkChangeNotifier::GetConnectionCost());

  // Clear explicit cost to CONNECTION_COST_UNKNOWN on cellular (METERED).
  notifier()->OnConnectionChanged(
      NetworkChangeNotifier::CONNECTION_4G,
      NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  FastForwardUntilIdle();
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_METERED,
            NetworkChangeNotifier::GetConnectionCost());

  // With stored cost at UNKNOWN, std::nullopt leaves it UNKNOWN so switching
  // to Wi-Fi falls back to UNMETERED and notifies once.
  EXPECT_CALL(observer, OnConnectionCostChanged(
                            NetworkChangeNotifier::CONNECTION_COST_UNMETERED));
  notifier()->OnConnectionChanged(NetworkChangeNotifier::CONNECTION_WIFI,
                                  std::nullopt);
  FastForwardUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_EQ(NetworkChangeNotifier::CONNECTION_COST_UNMETERED,
            NetworkChangeNotifier::GetConnectionCost());

  NetworkChangeNotifier::RemoveConnectionCostObserver(&observer);
}

}  // namespace net
