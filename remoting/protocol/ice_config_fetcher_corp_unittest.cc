// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/protocol/ice_config_fetcher_corp.h"

#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/run_loop.h"
#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "net/base/url_util.h"
#include "net/http/http_request_headers.h"
#include "remoting/base/buildflags.h"
#include "remoting/base/http_status.h"
#include "remoting/base/internal_headers.h"
#include "remoting/base/oauth_token_info.h"
#include "remoting/base/passthrough_oauth_token_getter.h"
#include "remoting/base/protobuf_http_test_responder.h"
#include "remoting/base/service_urls.h"
#include "remoting/proto/network_traversal_service.h"
#include "remoting/protocol/ice_config.h"
#include "remoting/protocol/ice_config_fetcher.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/p2p/base/port_allocator.h"
#include "third_party/webrtc/rtc_base/socket_address.h"
#include "url/gurl.h"

namespace remoting::protocol {

namespace {

using ::testing::_;
using ::testing::Optional;

using MockOnResultCallback =
    base::MockCallback<IceConfigFetcher::OnIceConfigCallback>;

constexpr char kFakeAccessToken[] = "fake_corp_access_token";
constexpr base::TimeDelta kLifetimeDuration = base::Hours(12);

}  // namespace

class IceConfigFetcherCorpTest : public testing::Test {
 protected:
  std::unique_ptr<MockOnResultCallback> SendRequest(
      base::RunLoop& run_loop_to_quit,
      std::optional<IceConfig>& out_config) {
    auto mock_on_result = std::make_unique<MockOnResultCallback>();
    EXPECT_CALL(*mock_on_result, Run(_))
        .WillOnce([&run_loop_to_quit,
                   &out_config](std::optional<IceConfig> ice_config) {
          out_config = std::move(ice_config);
          run_loop_to_quit.Quit();
        });

    fetcher_->GetIceConfig(mock_on_result->Get());
    return mock_on_result;
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  ProtobufHttpTestResponder test_responder_;
  std::unique_ptr<IceConfigFetcherCorp> fetcher_ =
      std::make_unique<IceConfigFetcherCorp>(
          test_responder_.GetUrlLoaderFactory(),
          std::make_unique<PassthroughOAuthTokenGetter>(
              OAuthTokenInfo(kFakeAccessToken)));
};

TEST_F(IceConfigFetcherCorpTest, VerifyGetRequestProperties) {
  base::RunLoop run_loop;
  std::optional<IceConfig> received_config;
  auto mock_on_result = SendRequest(run_loop, received_config);

  ASSERT_EQ(test_responder_.GetNumPending(), 1);
  const auto& pending_request = test_responder_.GetMostRecentPendingRequest();
  EXPECT_EQ(pending_request.request.method,
            net::HttpRequestHeaders::kGetMethod);
  EXPECT_EQ(pending_request.request.request_body, nullptr);
  EXPECT_THAT(pending_request.request.headers.GetHeader(
                  net::HttpRequestHeaders::kAuthorization),
              Optional(std::string("Bearer ") + kFakeAccessToken));
  const GURL expected_url = net::AppendOrReplaceQueryParameter(
      GURL("https://" + ServiceUrls::GetInstance()->remoting_corp_endpoint() +
           std::string(internal::GetGenerateIceConfigRequestPath())),
      "alt", "proto");
  EXPECT_EQ(pending_request.request.url, expected_url);

  std::unique_ptr<internal::GenerateIceConfigResponse> response =
      internal::GetGenerateIceConfigResponseForTesting(
          internal::GenerateIceConfigResponseStruct{});
  test_responder_.AddResponseToMostRecentRequestUrl(*response);
  run_loop.Run();

  EXPECT_TRUE(received_config.has_value());
}

TEST_F(IceConfigFetcherCorpTest, RetryOnTransientError) {
  base::RunLoop run_loop;
  bool callback_invoked = false;
  std::optional<IceConfig> received_config;

  MockOnResultCallback mock_on_result;
  EXPECT_CALL(mock_on_result, Run(_))
      .WillOnce([&](std::optional<IceConfig> ice_config) {
        callback_invoked = true;
        received_config = std::move(ice_config);
        run_loop.Quit();
      });

  fetcher_->GetIceConfig(mock_on_result.Get());
  ASSERT_EQ(test_responder_.GetNumPending(), 1);
  std::string url = test_responder_.GetMostRecentRequestUrl();

  test_responder_.AddError(
      url, HttpStatus(HttpStatus::Code::UNAVAILABLE, "unavailable"));
  // Allow the transient error response to be processed before the minimum
  // retry backoff (500ms) elapses.
  task_environment_.FastForwardBy(base::Milliseconds(100));
  EXPECT_FALSE(callback_invoked);

  std::unique_ptr<internal::GenerateIceConfigResponse> response =
      internal::GetGenerateIceConfigResponseForTesting(
          internal::GenerateIceConfigResponseStruct{});
  test_responder_.AddResponse(url, *response);
  task_environment_.FastForwardBy(base::Seconds(10));
  run_loop.Run();

  EXPECT_TRUE(callback_invoked);
  EXPECT_TRUE(received_config.has_value());
}

TEST_F(IceConfigFetcherCorpTest, FailedRequest) {
  base::RunLoop run_loop;
  std::optional<IceConfig> received_config;
  auto mock_on_result = SendRequest(run_loop, received_config);

  ASSERT_GT(test_responder_.GetNumPending(), 0);
  test_responder_.AddErrorToMostRecentRequestUrl(
      HttpStatus(HttpStatus::Code::INVALID_ARGUMENT, "invalid"));
  run_loop.Run();

  EXPECT_FALSE(received_config.has_value());
}

TEST_F(IceConfigFetcherCorpTest, DestroyedDuringPendingRequest) {
  MockOnResultCallback mock_on_result;
  EXPECT_CALL(mock_on_result, Run(_)).Times(0);

  fetcher_->GetIceConfig(mock_on_result.Get());
  ASSERT_EQ(test_responder_.GetNumPending(), 1);

  // Destroying the fetcher tears down `service_client_` and cancels the
  // pending request without invoking the callback.
  fetcher_.reset();
  std::unique_ptr<internal::GenerateIceConfigResponse> response =
      internal::GetGenerateIceConfigResponseForTesting(
          internal::GenerateIceConfigResponseStruct{});
  test_responder_.AddResponseToMostRecentRequestUrl(*response);
  task_environment_.FastForwardUntilNoTasksRemain();
}

TEST_F(IceConfigFetcherCorpTest, ParseEmptyResponse) {
  auto now = base::Time::Now();
  internal::GenerateIceConfigResponseStruct response_struct;
  response_struct.lifetime_duration = kLifetimeDuration;

  IceConfig config = IceConfigFetcherCorp::ParseIceConfig(response_struct);

  EXPECT_FALSE(config.is_null());
  EXPECT_TRUE(config.turn_servers.empty());
  EXPECT_TRUE(config.stun_servers.empty());
  EXPECT_EQ(config.max_bitrate_kbps, 0);
  EXPECT_EQ(config.expiration_time, now);
}

TEST_F(IceConfigFetcherCorpTest, ParseStunOnlyResponse) {
  auto now = base::Time::Now();
  internal::GenerateIceConfigResponseStruct response_struct;
  response_struct.lifetime_duration = kLifetimeDuration;
  internal::StunServerStruct stun_server;
  stun_server.urls.push_back("stun:stun_server.com:18344");
  response_struct.stun_servers.push_back(std::move(stun_server));

  IceConfig config = IceConfigFetcherCorp::ParseIceConfig(response_struct);

  EXPECT_TRUE(config.turn_servers.empty());
  ASSERT_EQ(config.stun_servers.size(), 1U);
  EXPECT_EQ(config.stun_servers[0],
            webrtc::SocketAddress("stun_server.com", 18344));
  EXPECT_EQ(config.max_bitrate_kbps, 0);
  EXPECT_EQ(config.expiration_time, now + kLifetimeDuration);
}

TEST_F(IceConfigFetcherCorpTest, ParseTurnOnlyResponse) {
  auto now = base::Time::Now();
  internal::GenerateIceConfigResponseStruct response_struct;
  response_struct.lifetime_duration = kLifetimeDuration;

  internal::TurnServerStruct turn_server_1;
  turn_server_1.urls = {"turn:the_server.com", "turn:the_server_1.com"};
  turn_server_1.username = "user1";
  turn_server_1.credential = "pass1";
  response_struct.turn_servers.push_back(std::move(turn_server_1));

  internal::TurnServerStruct turn_server_2;
  turn_server_2.urls = {"turns:the_server.com", "turns:the_server_1.com"};
  turn_server_2.username = "user2";
  turn_server_2.credential = "pass2";
  turn_server_2.max_rate_kbps = 42;
  response_struct.turn_servers.push_back(std::move(turn_server_2));

  internal::TurnServerStruct turn_server_3;
  turn_server_3.urls = {"turn:my_server.com"};
  turn_server_3.username = "user3";
  turn_server_3.credential = "pass3";
  response_struct.turn_servers.push_back(std::move(turn_server_3));

  IceConfig config = IceConfigFetcherCorp::ParseIceConfig(response_struct);

  ASSERT_EQ(config.turn_servers.size(), 5U);
  EXPECT_EQ(config.turn_servers[0],
            webrtc::RelayServerConfig("the_server.com", 3478, "user1", "pass1",
                                      webrtc::PROTO_UDP, false));
  EXPECT_EQ(config.turn_servers[1],
            webrtc::RelayServerConfig("the_server_1.com", 3478, "user1",
                                      "pass1", webrtc::PROTO_UDP, false));
  EXPECT_EQ(config.turn_servers[2],
            webrtc::RelayServerConfig("the_server.com", 5349, "user2", "pass2",
                                      webrtc::PROTO_TCP, true));
  EXPECT_EQ(config.turn_servers[3],
            webrtc::RelayServerConfig("the_server_1.com", 5349, "user2",
                                      "pass2", webrtc::PROTO_TCP, true));
  EXPECT_EQ(config.turn_servers[4],
            webrtc::RelayServerConfig("my_server.com", 3478, "user3", "pass3",
                                      webrtc::PROTO_UDP, false));
  EXPECT_TRUE(config.stun_servers.empty());
  EXPECT_EQ(config.max_bitrate_kbps, 42);
  EXPECT_EQ(config.expiration_time, now + kLifetimeDuration);
}

TEST_F(IceConfigFetcherCorpTest, ParseMaxBitrate) {
  internal::GenerateIceConfigResponseStruct response_struct;
  response_struct.lifetime_duration = kLifetimeDuration;

  internal::TurnServerStruct turn_server_1;
  turn_server_1.urls = {"turn:server1.com"};
  turn_server_1.username = "user1";
  turn_server_1.credential = "pass1";
  turn_server_1.max_rate_kbps = 10;
  response_struct.turn_servers.push_back(std::move(turn_server_1));

  internal::TurnServerStruct turn_server_2;
  turn_server_2.urls = {"turns:server2.com"};
  turn_server_2.username = "user2";
  turn_server_2.credential = "pass2";
  turn_server_2.max_rate_kbps = 5;  // Lowest positive value should be chosen.
  response_struct.turn_servers.push_back(std::move(turn_server_2));

  internal::TurnServerStruct turn_server_3;
  turn_server_3.urls = {"turn:server3.com"};
  turn_server_3.username = "user3";
  turn_server_3.credential = "pass3";
  turn_server_3.max_rate_kbps = 7;  // Higher value after min should not win.
  response_struct.turn_servers.push_back(std::move(turn_server_3));

  internal::TurnServerStruct turn_server_4;
  turn_server_4.urls = {"turn:server4.com"};
  turn_server_4.username = "user4";
  turn_server_4.credential = "pass4";
  turn_server_4.max_rate_kbps = 0;  // Non-positive value should be ignored.
  response_struct.turn_servers.push_back(std::move(turn_server_4));

  internal::TurnServerStruct turn_server_5;
  turn_server_5.urls = {"turn:server5.com"};
  turn_server_5.username = "user5";
  turn_server_5.credential = "pass5";
  turn_server_5.max_rate_kbps = -5;  // Negative value should be ignored.
  response_struct.turn_servers.push_back(std::move(turn_server_5));

  IceConfig config = IceConfigFetcherCorp::ParseIceConfig(response_struct);

  EXPECT_EQ(config.max_bitrate_kbps, 5);
}

TEST_F(IceConfigFetcherCorpTest, ParseMaxBitrateClampsToAvoidBpsOverflow) {
  internal::GenerateIceConfigResponseStruct response_struct;
  response_struct.lifetime_duration = kLifetimeDuration;

  internal::TurnServerStruct turn_server;
  turn_server.urls = {"turns:valid_turn.com"};
  turn_server.username = "user1";
  turn_server.credential = "pass1";
  turn_server.max_rate_kbps = std::numeric_limits<int64_t>::max();
  response_struct.turn_servers.push_back(std::move(turn_server));

  IceConfig config = IceConfigFetcherCorp::ParseIceConfig(response_struct);

  EXPECT_EQ(config.max_bitrate_kbps, std::numeric_limits<int>::max() / 1000);
}

TEST_F(IceConfigFetcherCorpTest, ParseStunAndTurnServers) {
  auto now = base::Time::Now();
  internal::GenerateIceConfigResponseStruct response_struct;
  response_struct.lifetime_duration = kLifetimeDuration;

  internal::StunServerStruct stun_server;
  stun_server.urls = {"stun:stun_server.com:18344"};
  response_struct.stun_servers.push_back(std::move(stun_server));

  internal::TurnServerStruct turn_server;
  turn_server.urls = {"turns:the_server.com"};
  turn_server.username = "user1";
  turn_server.credential = "pass1";
  response_struct.turn_servers.push_back(std::move(turn_server));

  IceConfig config = IceConfigFetcherCorp::ParseIceConfig(response_struct);

  ASSERT_EQ(config.stun_servers.size(), 1U);
  EXPECT_EQ(config.stun_servers[0],
            webrtc::SocketAddress("stun_server.com", 18344));
  ASSERT_EQ(config.turn_servers.size(), 1U);
  EXPECT_EQ(config.turn_servers[0],
            webrtc::RelayServerConfig("the_server.com", 5349, "user1", "pass1",
                                      webrtc::PROTO_TCP, true));
  EXPECT_EQ(config.expiration_time, now + kLifetimeDuration);
}

TEST_F(IceConfigFetcherCorpTest, ParseInvalidServerUrlsIgnored) {
  internal::GenerateIceConfigResponseStruct response_struct;
  response_struct.lifetime_duration = kLifetimeDuration;

  internal::StunServerStruct stun_server;
  stun_server.urls = {"http:not_a_stun_server", "turn:wrong_scheme.com",
                      "stun:valid_stun.com:19302"};
  response_struct.stun_servers.push_back(std::move(stun_server));

  internal::TurnServerStruct turn_server;
  turn_server.urls = {"invalid_url", "stun:wrong_scheme.com:19302",
                      "turns:valid_turn.com"};
  turn_server.username = "user1";
  turn_server.credential = "pass1";
  response_struct.turn_servers.push_back(std::move(turn_server));

  IceConfig config = IceConfigFetcherCorp::ParseIceConfig(response_struct);

  ASSERT_EQ(config.stun_servers.size(), 1U);
  EXPECT_EQ(config.stun_servers[0],
            webrtc::SocketAddress("valid_stun.com", 19302));
  ASSERT_EQ(config.turn_servers.size(), 1U);
  EXPECT_EQ(config.turn_servers[0],
            webrtc::RelayServerConfig("valid_turn.com", 5349, "user1", "pass1",
                                      webrtc::PROTO_TCP, true));
}

TEST_F(IceConfigFetcherCorpTest, ParseLifetimeDurationClamped) {
  auto now = base::Time::Now();
  internal::GenerateIceConfigResponseStruct response_struct;
  internal::StunServerStruct stun_server;
  stun_server.urls = {"stun:stun_server.com:19302"};
  response_struct.stun_servers.push_back(std::move(stun_server));

  response_struct.lifetime_duration = -base::Hours(1);
  IceConfig negative_config =
      IceConfigFetcherCorp::ParseIceConfig(response_struct);
  EXPECT_EQ(negative_config.expiration_time, now);

  response_struct.lifetime_duration = base::TimeDelta::Max();
  IceConfig max_config = IceConfigFetcherCorp::ParseIceConfig(response_struct);
  EXPECT_EQ(max_config.expiration_time, now + base::Days(7));
}

#if BUILDFLAG(REMOTING_INTERNAL)

TEST_F(IceConfigFetcherCorpTest, EndToEndDirectProtoResponse) {
  base::RunLoop run_loop;
  std::optional<IceConfig> received_config;
  auto mock_on_result = SendRequest(run_loop, received_config);

  ASSERT_EQ(test_responder_.GetNumPending(), 1);
  EXPECT_EQ(test_responder_.GetMostRecentPendingRequest().request.url.path(),
            internal::GetGenerateIceConfigRequestPath());

  auto now = base::Time::Now();
  internal::GenerateIceConfigResponse proto_response;
  proto_response.mutable_lifetime_duration()->set_seconds(43200);
  proto_response.mutable_lifetime_duration()->set_nanos(500'000'000);
  proto_response.add_stun_servers()->add_urls("stun:stun_server.com:18344");
  auto* turn_server_1 = proto_response.add_turn_servers();
  turn_server_1->add_urls("turns:turn1.example.com");
  turn_server_1->set_username("user1");
  turn_server_1->set_credential("pass1");
  turn_server_1->set_max_rate_kbps(42);
  auto* turn_server_2 = proto_response.add_turn_servers();
  turn_server_2->add_urls("turn:turn2.example.com:19302");
  turn_server_2->set_username("user2");
  turn_server_2->set_credential("pass2");

  test_responder_.AddResponseToMostRecentRequestUrl(proto_response);
  run_loop.Run();

  ASSERT_TRUE(received_config.has_value());
  ASSERT_EQ(received_config->stun_servers.size(), 1U);
  EXPECT_EQ(received_config->stun_servers[0],
            webrtc::SocketAddress("stun_server.com", 18344));
  ASSERT_EQ(received_config->turn_servers.size(), 2U);
  EXPECT_EQ(received_config->turn_servers[0],
            webrtc::RelayServerConfig("turn1.example.com", 5349, "user1",
                                      "pass1", webrtc::PROTO_TCP, true));
  EXPECT_EQ(received_config->turn_servers[1],
            webrtc::RelayServerConfig("turn2.example.com", 19302, "user2",
                                      "pass2", webrtc::PROTO_UDP, false));
  EXPECT_EQ(received_config->max_bitrate_kbps, 42);
  EXPECT_EQ(received_config->expiration_time,
            now + base::Seconds(43200) + base::Milliseconds(500));
}

TEST_F(IceConfigFetcherCorpTest, EndToEndHelperRoundTrip) {
  base::RunLoop run_loop;
  std::optional<IceConfig> received_config;
  auto mock_on_result = SendRequest(run_loop, received_config);

  auto now = base::Time::Now();
  internal::GenerateIceConfigResponseStruct response_struct;
  response_struct.lifetime_duration =
      kLifetimeDuration + base::Milliseconds(250);
  internal::StunServerStruct stun_server;
  stun_server.urls = {"stun:stun_server.com:18344"};
  response_struct.stun_servers.push_back(std::move(stun_server));
  internal::TurnServerStruct turn_server;
  turn_server.urls = {"turns:the_server.com"};
  turn_server.username = "user_rt";
  turn_server.credential = "pass_rt";
  turn_server.max_rate_kbps = 100;
  response_struct.turn_servers.push_back(std::move(turn_server));

  std::unique_ptr<internal::GenerateIceConfigResponse> response =
      internal::GetGenerateIceConfigResponseForTesting(response_struct);
  test_responder_.AddResponseToMostRecentRequestUrl(*response);
  run_loop.Run();

  ASSERT_TRUE(received_config.has_value());
  ASSERT_EQ(received_config->stun_servers.size(), 1U);
  EXPECT_EQ(received_config->stun_servers[0],
            webrtc::SocketAddress("stun_server.com", 18344));
  ASSERT_EQ(received_config->turn_servers.size(), 1U);
  EXPECT_EQ(received_config->turn_servers[0],
            webrtc::RelayServerConfig("the_server.com", 5349, "user_rt",
                                      "pass_rt", webrtc::PROTO_TCP, true));
  EXPECT_EQ(received_config->max_bitrate_kbps, 100);
  EXPECT_EQ(received_config->expiration_time,
            now + kLifetimeDuration + base::Milliseconds(250));

  // Verify helper handles infinite TimeDelta without crashing.
  internal::GenerateIceConfigResponseStruct max_duration_struct;
  max_duration_struct.lifetime_duration = base::TimeDelta::Max();
  std::unique_ptr<internal::GenerateIceConfigResponse> max_proto =
      internal::GetGenerateIceConfigResponseForTesting(max_duration_struct);
  ASSERT_TRUE(max_proto->has_lifetime_duration());
  EXPECT_GT(max_proto->lifetime_duration().seconds(), 0);
  EXPECT_EQ(max_proto->lifetime_duration().nanos(), 0);
}

#endif  // BUILDFLAG(REMOTING_INTERNAL)

}  // namespace remoting::protocol
