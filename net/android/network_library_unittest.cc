// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/android/network_library.h"

#include <errno.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/android/android_info.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/types/expected.h"
#include "net/android/network_change_notifier_factory_android.h"
#include "net/base/address_family.h"
#include "net/base/cronet_buildflags.h"
#include "net/base/features.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/net_errors.h"
#include "net/log/net_log_source.h"
#include "net/socket/socket_descriptor.h"
#include "net/socket/tcp_socket.h"
#include "net/socket/udp_socket.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace net::android {

TEST(NetworkLibraryTest, CaptivePortal) {
  EXPECT_FALSE(android::GetIsCaptivePortal());
}

TEST(NetworkLibraryTest, GetWifiSignalLevel) {
  std::optional<int32_t> signal_strength = android::GetWifiSignalLevel();
  if (!signal_strength.has_value())
    return;
  EXPECT_LE(0, signal_strength.value());
  EXPECT_GE(4, signal_strength.value());
}

TEST(NetworkLibraryTest, GetDnsSearchDomains) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_MARSHMALLOW) {
    GTEST_SKIP() << "Cannot call or test GetDnsServers() in pre-M.";
  }

  std::vector<IPEndPoint> dns_servers;
  bool dns_over_tls_active;
  std::string dns_over_tls_hostname;
  std::vector<std::string> search_suffixes;

  if (!GetCurrentDnsServers(&dns_servers, &dns_over_tls_active,
                            &dns_over_tls_hostname, &search_suffixes)) {
    return;
  }

  for (std::string suffix : search_suffixes) {
    EXPECT_FALSE(suffix.empty());
  }
}

TEST(NetworkLibraryTest, GetDnsSearchDomainsForNetwork) {
  base::test::TaskEnvironment task_environment;

  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_P) {
    GTEST_SKIP() << "Cannot call or test GetDnsServersForNetwork() in pre-P.";
  }

  NetworkChangeNotifierFactoryAndroid ncn_factory;
  NetworkChangeNotifier::DisableForTest ncn_disable_for_test;
  std::unique_ptr<NetworkChangeNotifier> ncn(ncn_factory.CreateInstance());
  EXPECT_TRUE(NetworkChangeNotifier::AreNetworkHandlesSupported());

  auto default_network_handle = NetworkChangeNotifier::GetDefaultNetwork();
  if (default_network_handle == handles::kInvalidNetworkHandle)
    GTEST_SKIP() << "Could not retrieve a working active network handle.";

  std::vector<IPEndPoint> dns_servers;
  bool dns_over_tls_active;
  std::string dns_over_tls_hostname;
  std::vector<std::string> search_suffixes;

  if (!GetDnsServersForNetwork(&dns_servers, &dns_over_tls_active,
                               &dns_over_tls_hostname, &search_suffixes,
                               default_network_handle)) {
    return;
  }

  for (std::string suffix : search_suffixes) {
    EXPECT_FALSE(suffix.empty());
  }
}

TEST(NetworkLibraryTest, BindToNetwork) {
  base::test::TaskEnvironment task_environment;

  NetworkChangeNotifierFactoryAndroid ncn_factory;
  NetworkChangeNotifier::DisableForTest ncn_disable_for_test;
  std::unique_ptr<NetworkChangeNotifier> ncn(ncn_factory.CreateInstance());
  std::unique_ptr<TCPSocket> socket_tcp_ipv4 =
      TCPSocket::Create(nullptr, nullptr, NetLogSource());
  ASSERT_EQ(OK, socket_tcp_ipv4->Open(ADDRESS_FAMILY_IPV4));
  std::unique_ptr<TCPSocket> socket_tcp_ipv6 =
      TCPSocket::Create(nullptr, nullptr, NetLogSource());
  ASSERT_EQ(OK, socket_tcp_ipv6->Open(ADDRESS_FAMILY_IPV6));
  UDPSocket socket_udp_ipv4(DatagramSocket::DEFAULT_BIND, nullptr,
                            NetLogSource());
  ASSERT_EQ(OK, socket_udp_ipv4.Open(ADDRESS_FAMILY_IPV4));
  UDPSocket socket_udp_ipv6(DatagramSocket::DEFAULT_BIND, nullptr,
                            NetLogSource());
  ASSERT_EQ(OK, socket_udp_ipv6.Open(ADDRESS_FAMILY_IPV6));
  std::array sockets{socket_tcp_ipv4->SocketDescriptorForTesting(),
                     socket_tcp_ipv6->SocketDescriptorForTesting(),
                     socket_udp_ipv4.SocketDescriptorForTesting(),
                     socket_udp_ipv6.SocketDescriptorForTesting()};

  static constexpr char kHistogramName[] = "Net.Android.BindToNetworkDuration";
  const bool is_marshmallow_or_later =
      base::android::android_info::sdk_int() >=
      base::android::android_info::SDK_VERSION_MARSHMALLOW;

  for (SocketDescriptor socket : sockets) {
    if (base::android::android_info::sdk_int() >=
        base::android::android_info::SDK_VERSION_LOLLIPOP) {
      EXPECT_TRUE(NetworkChangeNotifier::AreNetworkHandlesSupported());
      // Test successful binding.
      handles::NetworkHandle existing_network_handle =
          NetworkChangeNotifier::GetDefaultNetwork();
      if (existing_network_handle != handles::kInvalidNetworkHandle) {
        const base::HistogramTester histogram_tester;
        EXPECT_EQ(OK, BindToNetwork(socket, existing_network_handle));
        if (is_marshmallow_or_later) {
          histogram_tester.ExpectTotalCount(kHistogramName, 1);
        }
      }
      // Test invalid binding.
      {
        const base::HistogramTester histogram_tester;
        EXPECT_EQ(ERR_INVALID_ARGUMENT,
                  BindToNetwork(socket, handles::kInvalidNetworkHandle));
        histogram_tester.ExpectTotalCount(kHistogramName, 0);
      }
    }

    // Attempt to bind to a not existing handles::NetworkHandle.
    constexpr handles::NetworkHandle wrong_network_handle = 65536;
    const base::HistogramTester histogram_tester;
    int rv = BindToNetwork(socket, wrong_network_handle);
    if (base::android::android_info::sdk_int() <
        base::android::android_info::SDK_VERSION_LOLLIPOP) {
      EXPECT_EQ(ERR_NOT_IMPLEMENTED, rv);
    } else if (base::android::android_info::sdk_int() >=
                   base::android::android_info::SDK_VERSION_LOLLIPOP &&
               !is_marshmallow_or_later) {
      // On Lollipop, we assume if the user has a handles::NetworkHandle that
      // they must have gotten it from a legitimate source, so if binding to the
      // network fails it's assumed to be because the network went away so
      // ERR_NETWORK_CHANGED is returned. In this test the network never existed
      // anyhow. ConnectivityService.MAX_NET_ID is 65535, so 65536 won't be
      // used.
      EXPECT_EQ(ERR_NETWORK_CHANGED, rv);
    } else if (is_marshmallow_or_later) {
      // On Marshmallow and newer releases, the handles::NetworkHandle is munged
      // by Network.getNetworkHandle() and 65536 isn't munged so it's rejected.
      EXPECT_EQ(ERR_INVALID_ARGUMENT, rv);
      histogram_tester.ExpectTotalCount(kHistogramName, 1);
    }
  }
}

TEST(NetworkLibraryTest, GetEchMode) {
  // Verifies that GetEchMode can be called without crashing and returns
  // the expected default on current test environments.
  EchMode mode = GetEchMode("example.com");

  if (base::android::android_info::sdk_int() <=
      base::android::android_info::SDK_VERSION_BAKLAVA) {
    EXPECT_EQ(EchMode::kOpportunistic, mode);
  } else {
    // On API 37+, just verify it's a valid enum value.
    EXPECT_TRUE(mode == EchMode::kDisabled || mode == EchMode::kOpportunistic ||
                mode == EchMode::kStrict);
  }
}

// Regression test for https://crbug.com/558378904.
TEST(NetworkLibraryTest, GetEchMode_InvalidHostname) {
  // Verifies that GetEchMode does not crash with an IllegalArgumentException
  // when given hostnames with a leading dot, returning kOpportunistic instead.
  EXPECT_EQ(EchMode::kOpportunistic, GetEchMode(".example.com"));
  EXPECT_EQ(EchMode::kOpportunistic, GetEchMode("."));
}

TEST(NetworkLibraryTest, GetNetworkBlockedReason_WeakSymbolPath) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kAvoidDlopenForNetworkBlockedReason);
  base::test::TaskEnvironment task_environment;

  std::unique_ptr<TCPSocket> socket =
      TCPSocket::Create(nullptr, nullptr, NetLogSource());
  ASSERT_EQ(OK, socket->Open(ADDRESS_FAMILY_IPV4));

  errno = EINPROGRESS;
  EXPECT_EQ(NetworkBlockedReason::kNone,
            GetNetworkBlockedReason(socket->SocketDescriptorForTesting()));
  EXPECT_EQ(EINPROGRESS, errno);

  errno = EPERM;
  EXPECT_EQ(NetworkBlockedReason::kNone,
            GetNetworkBlockedReason(kInvalidSocket));
  EXPECT_EQ(EPERM, errno);
}

TEST(NetworkLibraryTest, GetNetworkBlockedReason_LegacyDlopenPath) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAvoidDlopenForNetworkBlockedReason);
  base::test::TaskEnvironment task_environment;

  std::unique_ptr<TCPSocket> socket =
      TCPSocket::Create(nullptr, nullptr, NetLogSource());
  ASSERT_EQ(OK, socket->Open(ADDRESS_FAMILY_IPV4));

  errno = EINPROGRESS;
  EXPECT_EQ(NetworkBlockedReason::kNone,
            GetNetworkBlockedReason(socket->SocketDescriptorForTesting()));
  EXPECT_EQ(EINPROGRESS, errno);

  errno = EPERM;
  EXPECT_EQ(NetworkBlockedReason::kNone,
            GetNetworkBlockedReason(kInvalidSocket));
  EXPECT_EQ(EPERM, errno);
}

TEST(NetworkLibraryTest,
     GetNetworkBlockedReason_LocalNetworkPermissionCheckDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kAvoidDlopenForNetworkBlockedReason},
      /*disabled_features=*/{features::kLocalNetworkPermissionCheck});
  base::test::TaskEnvironment task_environment;

  std::unique_ptr<TCPSocket> socket =
      TCPSocket::Create(nullptr, nullptr, NetLogSource());
  ASSERT_EQ(OK, socket->Open(ADDRESS_FAMILY_IPV4));

  errno = EINPROGRESS;
  EXPECT_EQ(NetworkBlockedReason::kNone,
            GetNetworkBlockedReason(socket->SocketDescriptorForTesting()));
  EXPECT_EQ(EINPROGRESS, errno);

  errno = EPERM;
  EXPECT_EQ(NetworkBlockedReason::kNone,
            GetNetworkBlockedReason(kInvalidSocket));
  EXPECT_EQ(EPERM, errno);
}

#if BUILDFLAG(CRONET_FOR_AOSP_BUILD)
TEST(NetworkLibraryTest, SortAddressesSupported) {
  EXPECT_TRUE(IsSortAddressesSupported());
}

TEST(NetworkLibraryTest, SortAddressesEmpty) {
  const base::HistogramTester histogram_tester;
  ASSERT_OK_AND_ASSIGN(auto empty_result,
                       SortAddresses(handles::kInvalidNetworkHandle, {}));
  EXPECT_TRUE(empty_result.empty());
  histogram_tester.ExpectTotalCount("Net.Android.SortAddressesDuration", 1);
}

TEST(NetworkLibraryTest, SortAddressesSingle) {
  const base::HistogramTester histogram_tester;
  ASSERT_OK_AND_ASSIGN(IPAddress addr, IPAddress::FromIPLiteral("192.0.2.1"));
  std::vector<IPAddress> single = {addr};
  ASSERT_OK_AND_ASSIGN(auto single_result,
                       SortAddresses(handles::kInvalidNetworkHandle, single));
  EXPECT_EQ(single_result, single);
  histogram_tester.ExpectTotalCount("Net.Android.SortAddressesDuration", 1);
}

TEST(NetworkLibraryTest, SortAddressesMulti) {
  const base::HistogramTester histogram_tester;
  std::vector<IPAddress> addrs = {
      IPAddress::IPv4Localhost(),
      IPAddress::IPv6Localhost(),
  };
  ASSERT_OK_AND_ASSIGN(auto result,
                       SortAddresses(handles::kInvalidNetworkHandle, addrs));
  // RFC 6724 places `::1` (precedence 50) ahead of `127.0.0.1` (35).
  EXPECT_THAT(result, ::testing::ElementsAre(IPAddress::IPv6Localhost(),
                                             IPAddress::IPv4Localhost()));
  histogram_tester.ExpectTotalCount("Net.Android.SortAddressesDuration", 1);
}
#else
TEST(NetworkLibraryTest, SortAddressesNotSupported) {
  EXPECT_FALSE(IsSortAddressesSupported());
}
#endif  // BUILDFLAG(CRONET_FOR_AOSP_BUILD)

TEST(NetworkLibraryTest, GetRequestedTrustAnchorIds) {
  // Verifies that GetRequestedTrustAnchorIds can be called without crashing.
  (void)GetRequestedTrustAnchorIds("example.com");
}

TEST(NetworkLibraryTest, GetRequestedTrustAnchorIds_InvalidHostname) {
  // Verifies that GetRequestedTrustAnchorIds does not crash with an
  // IllegalArgumentException on hostnames with a leading dot.
  EXPECT_EQ(std::nullopt, GetRequestedTrustAnchorIds(".example.com"));
  EXPECT_EQ(std::nullopt, GetRequestedTrustAnchorIds("."));
}

}  // namespace net::android
