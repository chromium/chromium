// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/http/alternative_service.h"

#include <string>

#include "net/base/port_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/scheme_host_port.h"

namespace net {
namespace {

TEST(AlternativeServicesTest, IsProtocolEnabledHttp11) {
  EXPECT_TRUE(IsProtocolEnabled(NextProto::kProtoHTTP11,
                                /*is_http2_enabled=*/false,
                                /*is_quic_enabled=*/false));
  EXPECT_TRUE(IsProtocolEnabled(NextProto::kProtoHTTP11,
                                /*is_http2_enabled=*/false,
                                /*is_quic_enabled=*/true));
  EXPECT_TRUE(IsProtocolEnabled(NextProto::kProtoHTTP11,
                                /*is_http2_enabled=*/true,
                                /*is_quic_enabled=*/false));
  EXPECT_TRUE(IsProtocolEnabled(NextProto::kProtoHTTP11,
                                /*is_http2_enabled=*/true,
                                /*is_quic_enabled=*/true));
}

TEST(AlternativeServicesTest, IsProtocolEnabledHttp2) {
  EXPECT_FALSE(IsProtocolEnabled(NextProto::kProtoHTTP2,
                                 /*is_http2_enabled=*/false,
                                 /*is_quic_enabled=*/false));
  EXPECT_FALSE(IsProtocolEnabled(NextProto::kProtoHTTP2,
                                 /*is_http2_enabled=*/false,
                                 /*is_quic_enabled=*/true));
  EXPECT_TRUE(IsProtocolEnabled(NextProto::kProtoHTTP2,
                                /*is_http2_enabled=*/true,
                                /*is_quic_enabled=*/false));
  EXPECT_TRUE(IsProtocolEnabled(NextProto::kProtoHTTP2,
                                /*is_http2_enabled=*/true,
                                /*is_quic_enabled=*/true));
}

TEST(AlternativeServicesTest, IsProtocolEnabledQuic) {
  EXPECT_FALSE(IsProtocolEnabled(NextProto::kProtoQUIC,
                                 /*is_http2_enabled=*/false,
                                 /*is_quic_enabled=*/false));
  EXPECT_TRUE(IsProtocolEnabled(NextProto::kProtoQUIC,
                                /*is_http2_enabled=*/false,
                                /*is_quic_enabled=*/true));
  EXPECT_FALSE(IsProtocolEnabled(NextProto::kProtoQUIC,
                                 /*is_http2_enabled=*/true,
                                 /*is_quic_enabled=*/false));
  EXPECT_TRUE(IsProtocolEnabled(NextProto::kProtoQUIC,
                                /*is_http2_enabled=*/true,
                                /*is_quic_enabled=*/true));
}

TEST(AlternativeServicesTest, IsValidAlternativeServiceOriginValid) {
  const url::SchemeHostPort kValidOrigins[] = {
      url::SchemeHostPort("https", "foo.test", 443),
      url::SchemeHostPort("http", "foo.test", 80),
      url::SchemeHostPort("https", "foo-bar.test", 443),
      url::SchemeHostPort("https", "foo_bar.test", 443),
      url::SchemeHostPort("https", "foo.test.", 443),
      url::SchemeHostPort("https", "localhost", 443),
      url::SchemeHostPort("https", std::string(63, 'a') + ".test", 443),
      url::SchemeHostPort("https", "foo.test", 1024),
      url::SchemeHostPort("https", "foo.test", 8080),
      url::SchemeHostPort("https", "foo.test", 65535),
      url::SchemeHostPort("https", "1.2.3.4", 443),
      // SchemeHostPort always brackets IPv6 literals.
      url::SchemeHostPort("https", "[::1]", 443),
      url::SchemeHostPort("https", "[2001:db8::1]", 444),
  };
  for (const auto& origin : kValidOrigins) {
    SCOPED_TRACE(origin.Serialize());
    ASSERT_TRUE(origin.IsValid());
    EXPECT_TRUE(IsValidAlternativeServiceOrigin(origin));
  }
}

TEST(AlternativeServicesTest, IsValidAlternativeServiceOriginInvalidHost) {
  // Hosts that SchemeHostPort accepts, but which aren't valid DNS names.
  const std::string kInvalidHosts[] = {
      "a!b.test",
      "a$b.test",
      std::string(64, 'a') + ".test",
  };
  for (const auto& host : kInvalidHosts) {
    SCOPED_TRACE(host);
    const url::SchemeHostPort origin("https", host, 443);
    ASSERT_TRUE(origin.IsValid());
    EXPECT_FALSE(IsValidAlternativeServiceOrigin(origin));
  }

  // Invalid SchemeHostPorts should also be rejected.
  EXPECT_FALSE(IsValidAlternativeServiceOrigin(url::SchemeHostPort()));
}

TEST(AlternativeServicesTest, IsValidAlternativeServiceOriginRestrictedPort) {
  const url::SchemeHostPort kInvalidOrigins[] = {
      url::SchemeHostPort("https", "foo.test", 0),
      url::SchemeHostPort("https", "foo.test", 25),
      url::SchemeHostPort("https", "foo.test", 6667),
      url::SchemeHostPort("https", "foo.test", 10080),
      url::SchemeHostPort("http", "foo.test", 25),
      url::SchemeHostPort("https", "1.2.3.4", 25),
      url::SchemeHostPort("https", "[::1]", 25),
  };
  for (const auto& origin : kInvalidOrigins) {
    SCOPED_TRACE(origin.Serialize());
    ASSERT_TRUE(origin.IsValid());
    EXPECT_FALSE(IsValidAlternativeServiceOrigin(origin));
  }
}

TEST(AlternativeServicesTest,
     IsValidAlternativeServiceOriginExplicitlyAllowedPort) {
  const url::SchemeHostPort kOrigin("https", "foo.test", 25);
  EXPECT_FALSE(IsValidAlternativeServiceOrigin(kOrigin));
  ScopedPortException port_exception(25);
  EXPECT_TRUE(IsValidAlternativeServiceOrigin(kOrigin));
}

TEST(AlternativeServicesTest, IsValidAlternativeServiceDestinationValid) {
  const AlternativeService kValidAlternativeServices[] = {
      AlternativeService(NextProto::kProtoQUIC, "foo.test", 443),
      AlternativeService(NextProto::kProtoHTTP2, "foo.test", 443),
      // An empty host means the origin's host.
      AlternativeService(NextProto::kProtoQUIC, "", 443),
      // Hosts that aren't canonical only because of their case are allowed.
      AlternativeService(NextProto::kProtoQUIC, "FOO.test", 443),
      AlternativeService(NextProto::kProtoQUIC, "foo-bar.test", 443),
      AlternativeService(NextProto::kProtoQUIC, "foo_bar.test", 443),
      AlternativeService(NextProto::kProtoQUIC, "foo.test.", 443),
      AlternativeService(NextProto::kProtoQUIC, std::string(63, 'a') + ".test",
                         443),
      AlternativeService(NextProto::kProtoQUIC, "foo.test", 1024),
      AlternativeService(NextProto::kProtoQUIC, "foo.test", 65535),
      AlternativeService(NextProto::kProtoQUIC, "1.2.3.4", 443),
      // IPv6 literals may be either bracketed (e.g., when parsed from Alt-Svc
      // headers) or not (e.g., when created from a HostPortPair).
      AlternativeService(NextProto::kProtoQUIC, "[::1]", 443),
      AlternativeService(NextProto::kProtoQUIC, "::1", 443),
      AlternativeService(NextProto::kProtoQUIC, "[2001:db8::1]", 443),
      AlternativeService(NextProto::kProtoQUIC, "2001:db8::1", 443),
      // As with hostnames, IPv6 literals that aren't canonical only because of
      // their case are allowed.
      AlternativeService(NextProto::kProtoQUIC, "[2001:DB8::1]", 443),
      AlternativeService(NextProto::kProtoQUIC, "2001:DB8::1", 443),
  };
  for (const auto& alternative_service : kValidAlternativeServices) {
    SCOPED_TRACE(alternative_service.ToString());
    EXPECT_TRUE(IsValidAlternativeServiceDestination(alternative_service));
  }
}

TEST(AlternativeServicesTest, IsValidAlternativeServiceDestinationInvalidHost) {
  const std::string kInvalidHosts[] = {
      // Hosts that the URL spec allows, but which aren't valid DNS names.
      "a!b.test",
      "a*b.test",
      "a$b.test",
      std::string(64, 'a') + ".test",
      // Hosts that are invalid even according to the URL spec.
      "a b.test",
      "a\r\nb.test",
      std::string("a\0b.test", 8),
      "bar.test/",
      "bar.test:443",
      "user@bar.test",
      // Hosts that canonicalize to something other than a case-insensitive
      // match, even if the canonical version is valid.
      "a%62.test",
      "a%21b.test",
      "f\u00F3o.test",
      // Malformed IPv6 literals and bracketed non-IPv6 hosts.
      "[::1",
      "::1]",
      "[::1]]",
      "[[::1]]",
      "[::1]x",
      "[bar.test]",
      "[1.2.3.4]",
      "::g",
      // IP literals that canonicalize to something other than a
      // case-insensitive match.
      "%31.2.3.4",
      "%5b%3a%3a1%5d",
      "0x7f000001",
      "127.1",
      "01.2.3.4",
      "1.2.3.4.",
      "[0:0:0:0:0:0:0:1]",
      "0:0:0:0:0:0:0:1",
      "[::ffff:1.2.3.4]",
  };
  for (const auto& host : kInvalidHosts) {
    SCOPED_TRACE(host);
    EXPECT_FALSE(IsValidAlternativeServiceDestination(
        AlternativeService(NextProto::kProtoQUIC, host, 443)));
    EXPECT_FALSE(IsValidAlternativeServiceDestination(
        AlternativeService(NextProto::kProtoHTTP2, host, 443)));
  }
}

TEST(AlternativeServicesTest,
     IsValidAlternativeServiceDestinationRestrictedPort) {
  const AlternativeService kInvalidAlternativeServices[] = {
      AlternativeService(NextProto::kProtoQUIC, "foo.test", 0),
      AlternativeService(NextProto::kProtoQUIC, "foo.test", 25),
      AlternativeService(NextProto::kProtoQUIC, "foo.test", 6667),
      AlternativeService(NextProto::kProtoQUIC, "foo.test", 10080),
      AlternativeService(NextProto::kProtoHTTP2, "foo.test", 25),
      // An empty host doesn't skip the port check.
      AlternativeService(NextProto::kProtoQUIC, "", 25),
      AlternativeService(NextProto::kProtoQUIC, "1.2.3.4", 25),
      AlternativeService(NextProto::kProtoQUIC, "[::1]", 25),
      AlternativeService(NextProto::kProtoQUIC, "::1", 25),
  };
  for (const auto& alternative_service : kInvalidAlternativeServices) {
    SCOPED_TRACE(alternative_service.ToString());
    EXPECT_FALSE(IsValidAlternativeServiceDestination(alternative_service));
  }
}

TEST(AlternativeServicesTest,
     IsValidAlternativeServiceDestinationExplicitlyAllowedPort) {
  const AlternativeService kAlternativeService(NextProto::kProtoQUIC,
                                               "foo.test", 25);
  EXPECT_FALSE(IsValidAlternativeServiceDestination(kAlternativeService));
  ScopedPortException port_exception(25);
  EXPECT_TRUE(IsValidAlternativeServiceDestination(kAlternativeService));
}

}  // namespace
}  // namespace net
