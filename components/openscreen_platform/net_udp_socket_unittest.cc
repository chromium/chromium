// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/openscreen_platform/net_udp_socket.h"

#include "base/test/task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/openscreen/src/platform/api/udp_socket.h"
#include "third_party/openscreen/src/platform/base/error.h"
#include "third_party/openscreen/src/platform/base/ip_address.h"
#include "third_party/openscreen/src/platform/base/udp_packet.h"

using ::testing::StrictMock;

namespace openscreen_platform {

namespace {

using DscpMode = openscreen::UdpSocket::DscpMode;

class MockUdpSocketClient : public openscreen::UdpSocket::Client {
 public:
  MOCK_METHOD(void, OnBound, (openscreen::UdpSocket*), (override));
  MOCK_METHOD(void,
              OnError,
              (openscreen::UdpSocket*, const openscreen::Error&),
              (override));
  MOCK_METHOD(void,
              OnSendError,
              (openscreen::UdpSocket*, const openscreen::Error&),
              (override));
  MOCK_METHOD(void,
              OnRead,
              (openscreen::UdpSocket*,
               openscreen::ErrorOr<openscreen::UdpPacket>),
              (override));
};

}  // namespace

TEST(NetUdpSocketTest, SetDscpBeforeBindDoesNotCallClientOnError) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::MainThreadType::IO};
  StrictMock<MockUdpSocketClient> client;
  NetUdpSocket net_socket(
      &client,
      openscreen::IPEndpoint{openscreen::IPAddress::kV4LoopbackAddress(), 0});
  openscreen::UdpSocket* socket = &net_socket;

  socket->SetDscp(DscpMode::kAF41);
}

TEST(NetUdpSocketTest, SetDscpAfterBindDoesNotCallClientOnError) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::MainThreadType::IO};
  StrictMock<MockUdpSocketClient> client;
  NetUdpSocket net_socket(
      &client,
      openscreen::IPEndpoint{openscreen::IPAddress::kV4LoopbackAddress(), 0});
  openscreen::UdpSocket* socket = &net_socket;

  EXPECT_CALL(client, OnBound(socket));
  socket->Bind();
  EXPECT_NE(socket->GetLocalEndpoint().port, 0);

  socket->SetDscp(DscpMode::kAF41);
  socket->SetDscp(DscpMode::kEF);
  socket->SetDscp(DscpMode::kBestEffort);
}

}  // namespace openscreen_platform
