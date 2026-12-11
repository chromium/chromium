// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/devtools/device/cast_device_provider.h"

#include "base/functional/bind.h"
#include "base/test/scoped_command_line.h"
#include "chrome/browser/devtools/device/android_device_manager.h"
#include "chrome/browser/media/router/media_router_feature.h"
#include "net/base/host_port_pair.h"
#include "testing/gtest/include/gtest/gtest.h"

using local_discovery::ServiceDescription;
using DeviceInfo = AndroidDeviceManager::DeviceInfo;
using BrowserInfo = AndroidDeviceManager::BrowserInfo;

namespace {

void CompareDeviceInfo(bool* was_run,
                       const DeviceInfo& expected,
                       const DeviceInfo& actual) {
  EXPECT_EQ(expected.model, actual.model);
  EXPECT_EQ(expected.connected_state, actual.connected_state);

  const BrowserInfo& exp_br_info = expected.browser_info[0];
  const BrowserInfo& act_br_info = actual.browser_info[0];
  EXPECT_EQ(exp_br_info.socket_name, act_br_info.socket_name);
  EXPECT_EQ(exp_br_info.display_name, act_br_info.display_name);
  EXPECT_EQ(exp_br_info.type, act_br_info.type);

  *was_run = true;
}

void DummyCallback(bool* was_run, const DeviceInfo& device_info) {
  *was_run = true;
}

}  // namespace

class CastDeviceProviderTest : public ::testing::Test {
 public:
  CastDeviceProviderTest() = default;
  ~CastDeviceProviderTest() override = default;

  void SetUp() override {
    device_provider_ = base::MakeRefCounted<CastDeviceProvider>();
  }

  void SimulateAddDeviceToHostnameMap() {
    device_provider_->service_hostname_map_["host_name"] = "test_ip";
  }

  const std::map<std::string, std::string>& service_hostname_map() {
    return device_provider_->service_hostname_map_;
  }

  CastDeviceProvider* device_provider() { return device_provider_.get(); }

 private:
  scoped_refptr<CastDeviceProvider> device_provider_;
};

TEST_F(CastDeviceProviderTest, ServiceDiscovery) {
  // Create a cast service.
  const std::string cast_display_name = "FakeCast1337";
  const std::string cast_service_type = "_googlecast._tcp.local";
  const std::string cast_service_name = "abcdefgh";
  const std::string cast_service_model = "Fake Cast Device";

  ServiceDescription cast_service;
  cast_service.service_name = cast_service_name + "." + cast_service_type;
  cast_service.address = net::HostPortPair("192.168.1.101", 8009);
  cast_service.metadata.push_back("id=0123456789abcdef0123456789abcdef");
  cast_service.metadata.push_back("ve=00");
  cast_service.metadata.push_back("md=" + cast_service_model);
  cast_service.metadata.push_back("fn=" + cast_display_name);
  ASSERT_TRUE(cast_service.ip_address.AssignFromIPLiteral("192.168.1.101"));

  device_provider()->OnDeviceChanged(cast_service_type, true, cast_service);

  BrowserInfo exp_browser_info;
  exp_browser_info.socket_name = "9222";
  exp_browser_info.display_name = cast_display_name;  // From metadata::fn
  exp_browser_info.type = BrowserInfo::kTypeChrome;

  DeviceInfo expected;
  expected.model = cast_service_model;  // From metadata::md
  expected.connected_state = DeviceInfo::kConnected;
  expected.browser_info.push_back(exp_browser_info);

  bool was_run = false;
  // Callback should be run, and the queried service should match the expected.
  device_provider()->QueryDeviceInfo(
      cast_service.address.host(),
      base::BindOnce(&CompareDeviceInfo, &was_run, expected));
  ASSERT_TRUE(was_run);
  was_run = false;

  // Create a non-cast service.
  const std::string other_service_display_name = "OtherDevice";
  const std::string other_service_type = "_other._tcp.local";
  const std::string other_service_model = "Some Other Device";

  ServiceDescription other_service;
  other_service.service_name =
      other_service_display_name + "." + other_service_type;
  other_service.address = net::HostPortPair("10.64.1.101", 1234);
  other_service.metadata.push_back("id=0123456789abcdef0123456789abcdef");
  other_service.metadata.push_back("ve=00");
  other_service.metadata.push_back("md=" + other_service_model);
  ASSERT_TRUE(other_service.ip_address.AssignFromIPLiteral("10.64.1.101"));

  // Callback should not be run, since this service is not yet discovered.
  device_provider()->QueryDeviceInfo(other_service.address.host(),
                                     base::BindOnce(&DummyCallback, &was_run));
  ASSERT_FALSE(was_run);

  device_provider()->OnDeviceChanged(cast_service_type, true, other_service);

  // Callback should not be run, since non-cast services are not discovered by
  // this device provider.
  device_provider()->QueryDeviceInfo(other_service.address.host(),
                                     base::BindOnce(&DummyCallback, &was_run));
  ASSERT_FALSE(was_run);

  // Remove the cast service.
  device_provider()->OnDeviceRemoved(cast_service_type,
                                     cast_service.service_name);

  // Callback should not be run, since the cast service has been removed.
  device_provider()->QueryDeviceInfo(cast_service.address.host(),
                                     base::BindOnce(&DummyCallback, &was_run));
  ASSERT_FALSE(was_run);
}

TEST_F(CastDeviceProviderTest, LoopbackAddressIgnored) {
  const std::string cast_service_type = "_googlecast._tcp.local";
  const std::string loopback_host = "127.0.0.1";

  ServiceDescription cast_service;
  cast_service.service_name = "abcdefgh." + cast_service_type;
  cast_service.address = net::HostPortPair(loopback_host, 8009);
  cast_service.metadata.push_back("md=Fake Cast Device");
  cast_service.metadata.push_back("fn=FakeCast1337");
  ASSERT_TRUE(cast_service.ip_address.AssignFromIPLiteral(loopback_host));
  ASSERT_TRUE(cast_service.ip_address.IsLoopback());

  device_provider()->OnDeviceChanged(cast_service_type, true, cast_service);

  // Cast devices are expected to be on the local network, so a service
  // resolving to a publicly routable address must not be added.
  EXPECT_TRUE(service_hostname_map().empty());
  bool was_run = false;
  device_provider()->QueryDeviceInfo(loopback_host,
                                     base::BindOnce(&DummyCallback, &was_run));
  EXPECT_FALSE(was_run);
}

TEST_F(CastDeviceProviderTest, PubliclyRoutableAddressIgnored) {
  const std::string cast_service_type = "_googlecast._tcp.local";
  const std::string public_host = "8.8.8.8";

  ServiceDescription cast_service;
  cast_service.service_name = "abcdefgh." + cast_service_type;
  cast_service.address = net::HostPortPair(public_host, 8009);
  cast_service.metadata.push_back("md=Fake Cast Device");
  cast_service.metadata.push_back("fn=FakeCast1337");
  ASSERT_TRUE(cast_service.ip_address.AssignFromIPLiteral(public_host));
  ASSERT_TRUE(cast_service.ip_address.IsPubliclyRoutable());

  device_provider()->OnDeviceChanged(cast_service_type, true, cast_service);

  // Cast devices are expected to be on the local network, so a service
  // resolving to a publicly routable address must not be added.
  EXPECT_TRUE(service_hostname_map().empty());
  bool was_run = false;
  device_provider()->QueryDeviceInfo(public_host,
                                     base::BindOnce(&DummyCallback, &was_run));
  EXPECT_FALSE(was_run);
}

TEST_F(CastDeviceProviderTest, PubliclyRoutableAddressAcceptedWhenAllowed) {
  const std::string cast_service_type = "_googlecast._tcp.local";
  const std::string public_host = "8.8.8.8";

  ServiceDescription cast_service;
  cast_service.service_name = "abcdefgh." + cast_service_type;
  cast_service.address = net::HostPortPair(public_host, 8009);
  cast_service.metadata.push_back("md=Fake Cast Device");
  cast_service.metadata.push_back("fn=FakeCast1337");
  ASSERT_TRUE(cast_service.ip_address.AssignFromIPLiteral(public_host));
  ASSERT_TRUE(cast_service.ip_address.IsPubliclyRoutable());

  // Call OnDeviceChangedWithPref directly with allow_all_ips=true.
  device_provider()->OnDeviceChangedWithPref(cast_service_type, true, cast_service, true);

  // The service should be added since allow_all_ips is true.
  EXPECT_FALSE(service_hostname_map().empty());
  bool was_run = false;
  device_provider()->QueryDeviceInfo(public_host,
                                     base::BindOnce(&DummyCallback, &was_run));
  EXPECT_TRUE(was_run);
}

TEST_F(CastDeviceProviderTest, LocalHostAliasAddressesIgnored) {
  const std::string cast_service_type = "_googlecast._tcp.local";

  // Unspecified, "this network", and IPv4-mapped loopback addresses all reach
  // the local host, so they must be rejected like 127.0.0.1.
  for (const char* host :
       {"0.0.0.0", "0.1.2.3", "::", "::ffff:127.0.0.1", "::ffff:0.0.0.0"}) {
    SCOPED_TRACE(host);
    ServiceDescription cast_service;
    cast_service.service_name = "abcdefgh." + cast_service_type;
    cast_service.address = net::HostPortPair(host, 8009);
    cast_service.metadata.push_back("md=Fake Cast Device");
    cast_service.metadata.push_back("fn=FakeCast1337");
    ASSERT_TRUE(cast_service.ip_address.AssignFromIPLiteral(host));

    device_provider()->OnDeviceChanged(cast_service_type, true, cast_service);
    EXPECT_TRUE(service_hostname_map().empty());
  }
}

TEST_F(CastDeviceProviderTest, LocalHostAddressesIgnoredWhenAllIPsAllowed) {
  const std::string cast_service_type = "_googlecast._tcp.local";

  // The CastAllowAllIPs policy allows publicly routable addresses, but not
  // loopback or unspecified addresses.
  for (const char* host : {"127.0.0.1", "::1", "::ffff:127.0.0.1", "0.0.0.0",
                           "::", "::ffff:0.0.0.0"}) {
    SCOPED_TRACE(host);
    ServiceDescription cast_service;
    cast_service.service_name = "abcdefgh." + cast_service_type;
    cast_service.address = net::HostPortPair(host, 8009);
    cast_service.metadata.push_back("md=Fake Cast Device");
    cast_service.metadata.push_back("fn=FakeCast1337");
    ASSERT_TRUE(cast_service.ip_address.AssignFromIPLiteral(host));

    device_provider()->OnDeviceChangedWithPref(cast_service_type, true,
                                               cast_service, true);
    EXPECT_TRUE(service_hostname_map().empty());
  }
}

TEST_F(CastDeviceProviderTest, LocalHostAddressesAcceptedWithLoopbackSwitch) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      media_router::kCastAllowLoopbackDevices);
  const std::string cast_service_type = "_googlecast._tcp.local";

  for (const char* host : {"127.0.0.1", "::1", "0.0.0.0", "::"}) {
    SCOPED_TRACE(host);
    ServiceDescription cast_service;
    cast_service.service_name = "abcdefgh." + cast_service_type;
    cast_service.address = net::HostPortPair(host, 8009);
    cast_service.metadata.push_back("md=Fake Cast Device");
    cast_service.metadata.push_back("fn=FakeCast1337");
    ASSERT_TRUE(cast_service.ip_address.AssignFromIPLiteral(host));

    device_provider()->OnDeviceChanged(cast_service_type, true, cast_service);
    bool was_run = false;
    device_provider()->QueryDeviceInfo(
        host, base::BindOnce(&DummyCallback, &was_run));
    EXPECT_TRUE(was_run);
  }
}

TEST_F(CastDeviceProviderTest, OnPermissionRejected) {
  SimulateAddDeviceToHostnameMap();
  EXPECT_FALSE(service_hostname_map().empty());
  device_provider()->OnPermissionRejected();
  EXPECT_TRUE(service_hostname_map().empty());

  SimulateAddDeviceToHostnameMap();
  EXPECT_FALSE(service_hostname_map().empty());
  device_provider()->OnDeviceCacheFlushed("service_type");
  EXPECT_TRUE(service_hostname_map().empty());
}
