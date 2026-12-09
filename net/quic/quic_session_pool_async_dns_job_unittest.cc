// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "net/base/features.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/net_errors.h"
#include "net/base/request_priority.h"
#include "net/base/test_completion_callback.h"
#include "net/dns/mock_host_resolver.h"
#include "net/dns/public/host_resolver_results.h"
#include "net/http/http_stream.h"
#include "net/http/http_stream_pool_test_util.h"
#include "net/log/test_net_log.h"
#include "net/log/test_net_log_util.h"
#include "net/quic/address_utils.h"
#include "net/quic/mock_crypto_client_stream.h"
#include "net/quic/mock_crypto_client_stream_factory.h"
#include "net/quic/mock_quic_data.h"
#include "net/quic/quic_chromium_client_session.h"
#include "net/quic/quic_context.h"
#include "net/quic/quic_http_stream.h"
#include "net/quic/quic_session_pool.h"
#include "net/quic/quic_session_pool_peer.h"
#include "net/quic/quic_session_pool_test_base.h"
#include "net/socket/socket_test_util.h"
#include "net/ssl/test_static_ech_mode_getter.h"
#include "net/test/gtest_util.h"
#include "net/test/test_with_task_environment.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_error_codes.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_types.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/scheme_host_port.h"

namespace net::test {

namespace {

// Tests for QuicSessionPool::AsyncDnsJob. The job must be request-visibly
// equivalent to DirectJob, so the tests are parameterized over
// features::kAsyncQuicSession, which changes whether session creation is
// synchronous or asynchronous.
class QuicSessionPoolAsyncDnsJobTest : public QuicSessionPoolTestBase,
                                       public ::testing::TestWithParam<bool> {
 protected:
  static constexpr char kIpv6Addr1[] = "2001:db8::1";
  static constexpr char kIpv6Addr2[] = "2001:db8::2";
  static constexpr char kIpv4Addr1[] = "192.168.0.1";
  static constexpr char kIpv4Addr2[] = "192.168.0.2";

  // All features go through the base fixture, which settles them before any
  // test activity. A second ScopedFeatureList would swap the feature state
  // again while the task environment threads are already running.
  static std::vector<base::test::FeatureRef> EnabledFeatures(
      const std::vector<base::test::FeatureRef>& additional = {}) {
    std::vector<base::test::FeatureRef> enabled = additional;
    if (GetParam()) {
      enabled.push_back(features::kAsyncQuicSession);
    }
    return enabled;
  }

  static std::vector<base::test::FeatureRef> DisabledFeatures(
      const std::vector<base::test::FeatureRef>& additional = {}) {
    std::vector<base::test::FeatureRef> disabled = additional;
    if (!GetParam()) {
      disabled.push_back(features::kAsyncQuicSession);
    }
    return disabled;
  }

  // The slow timer delay the job reads from the feature param.
  static base::TimeDelta SlowTimerDelay() {
    return features::kQuicSlowTimerDelay.Get();
  }

  QuicSessionPoolAsyncDnsJobTest()
      : QuicSessionPoolAsyncDnsJobTest(EnabledFeatures(),
                                       DisabledFeatures(),
                                       {{features::kAsyncDnsQuicJob, {}}}) {}

  QuicSessionPoolAsyncDnsJobTest(
      std::vector<base::test::FeatureRef> enabled_features,
      std::vector<base::test::FeatureRef> disabled_features,
      std::vector<base::test::FeatureRefAndParams> enabled_features_with_params)
      : QuicSessionPoolTestBase(
            DefaultSupportedQuicVersions().front(),
            std::move(enabled_features),
            std::move(disabled_features),
            base::test::TaskEnvironment::TimeSource::MOCK_TIME,
            std::move(enabled_features_with_params)) {}

  bool async_quic_session() const { return GetParam(); }

  // Initializes the pool with `fake_resolver_` instead of `host_resolver_`.
  // Use for tests that drive partial resolver updates.
  void InitializeWithFakeResolver() {
    DCHECK(!pool_);
    pool_ = std::make_unique<QuicSessionPool>(
        net_log_.net_log(), &fake_resolver_, &ssl_config_service_,
        socket_factory_.get(), http_server_properties_.get(),
        cert_verifier_.get(), &transport_security_state_, proxy_delegate_.get(),
        /*sct_auditing_delegate=*/nullptr,
        /*SocketPerformanceWatcherFactory*/ nullptr,
        &crypto_client_stream_factory_, test_network_quality_estimator_.get(),
        &context_);
  }

  ServiceEndpoint MakeUsableEndpoint(std::string_view v4_addr) {
    return ServiceEndpointBuilder()
        .add_v4(v4_addr, kDefaultServerPort)
        .endpoint();
  }

  ServiceEndpoint MakeUsableEndpoint(std::string_view v4_addr1,
                                     std::string_view v4_addr2) {
    return ServiceEndpointBuilder()
        .add_v4(v4_addr1, kDefaultServerPort)
        .add_v4(v4_addr2, kDefaultServerPort)
        .endpoint();
  }

  ServiceEndpoint MakeUsableV6Endpoint(std::string_view v6_addr) {
    return ServiceEndpointBuilder()
        .add_v6(v6_addr, kDefaultServerPort)
        .endpoint();
  }

  ServiceEndpoint MakeUsableDualEndpoint(std::string_view v6_addr,
                                         std::string_view v4_addr) {
    return ServiceEndpointBuilder()
        .add_v6(v6_addr, kDefaultServerPort)
        .add_v4(v4_addr, kDefaultServerPort)
        .endpoint();
  }

  IPEndPoint MakeIPEndPoint(std::string_view addr) {
    IPAddress ip_address;
    CHECK(ip_address.AssignFromIPLiteral(addr));
    return IPEndPoint(ip_address, kDefaultServerPort);
  }

  using SuccessSource = QuicSessionPoolPeer::AsyncDnsJob::SuccessSource;

  FakeServiceEndpointResolver fake_resolver_;
  // For NetLog events test coverage.
  RecordingNetLogObserver net_log_observer_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         QuicSessionPoolAsyncDnsJobTest,
                         ::testing::Bool(),
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return info.param ? "AsyncQuicSession"
                                             : "SyncQuicSession";
                         });

// DNS completes synchronously and the session is established without waiting
// for server responses (0-RTT).
TEST_P(QuicSessionPoolAsyncDnsJobTest, DnsSyncSessionEstablishmentSync) {
  host_resolver_->set_synchronous_mode(true);
  host_resolver_->rules()->AddIPLiteralRule(kDefaultServerHostName,
                                            "192.168.0.1", "");
  Initialize();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  int rv = builder.CallRequest();
  if (async_quic_session()) {
    // Session creation is asynchronous, so the request cannot complete
    // synchronously even though everything else is synchronous.
    EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
    EXPECT_THAT(callback_.WaitForResult(), IsOk());
  } else {
    EXPECT_THAT(rv, IsOk());
  }
  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();

  EXPECT_FALSE(
      net_log_observer_
          .GetEntriesWithType(
              NetLogEventType::QUIC_SESSION_POOL_ASYNC_DNS_JOB_ATTEMPT_STARTED)
          .empty());
  EXPECT_FALSE(
      net_log_observer_
          .GetEntriesWithType(
              NetLogEventType::QUIC_SESSION_POOL_ASYNC_DNS_JOB_COMPLETE)
          .empty());
}

// DNS completes synchronously; the crypto handshake completes asynchronously.
TEST_P(QuicSessionPoolAsyncDnsJobTest, DnsSyncSessionEstablishmentAsync) {
  host_resolver_->set_synchronous_mode(true);
  host_resolver_->rules()->AddIPLiteralRule(kDefaultServerHostName,
                                            "192.168.0.1", "");
  Initialize();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  // Host resolution has already finished, so the one-shot signal must not be
  // promised.
  TestCompletionCallback host_resolution_callback;
  EXPECT_FALSE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
    // The session was created; its crypto handshake is still in flight.
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  } else {
    EXPECT_FALSE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// DNS completes asynchronously; everything after resolution completes without
// further asynchronous steps when session creation is synchronous.
TEST_P(QuicSessionPoolAsyncDnsJobTest, DnsAsyncSessionEstablishmentSync) {
  Initialize();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));

  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  // The one-shot host resolution signal carries the result of the progress
  // the job made after resolution.
  ASSERT_TRUE(host_resolution_callback.have_result());
  if (async_quic_session()) {
    EXPECT_THAT(host_resolution_callback.WaitForResult(),
                IsError(ERR_IO_PENDING));
  } else {
    EXPECT_THAT(host_resolution_callback.WaitForResult(), IsOk());
  }

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// DNS completes asynchronously and the crypto handshake completes
// asynchronously.
TEST_P(QuicSessionPoolAsyncDnsJobTest, DnsAsyncSessionEstablishmentAsync) {
  base::HistogramTester histograms;
  Initialize();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  } else {
    EXPECT_FALSE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  // An attempt is in flight when the host resolution signal fires.
  EXPECT_THAT(host_resolution_callback.WaitForResult(),
              IsError(ERR_IO_PENDING));
  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
  histograms.ExpectUniqueTimeSample(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Success.First.IPv4",
      base::TimeDelta(), 1);
}

// DNS succeeds but provides zero endpoints. The job must fail with
// ERR_DNS_NO_MATCHING_SUPPORTED_ALPN, matching DirectJob.
TEST_P(QuicSessionPoolAsyncDnsJobTest, DnsSucceedsWithZeroEndpoints) {
  host_resolver_->rules()->AddRule(
      kDefaultServerHostName, MockHostResolverBase::RuleResolver::RuleResult(
                                  std::vector<HostResolverEndpointResult>()));
  Initialize();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_THAT(callback_.WaitForResult(),
              IsError(ERR_DNS_NO_MATCHING_SUPPORTED_ALPN));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));
}

// Same as the above, but DNS completes synchronously.
TEST_P(QuicSessionPoolAsyncDnsJobTest, DnsSucceedsWithZeroEndpointsSync) {
  host_resolver_->set_synchronous_mode(true);
  host_resolver_->rules()->AddRule(
      kDefaultServerHostName, MockHostResolverBase::RuleResolver::RuleResult(
                                  std::vector<HostResolverEndpointResult>()));
  Initialize();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(),
              IsError(ERR_DNS_NO_MATCHING_SUPPORTED_ALPN));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));
}

// DNS provides endpoints, but none of them is usable for QUIC because no
// endpoint advertises a matching ALPN.
TEST_P(QuicSessionPoolAsyncDnsJobTest, NoEndpointUsableForQuic) {
  quic_params_->supported_versions = {version_};
  std::vector<HostResolverEndpointResult> endpoints(2);
  endpoints[0].ip_endpoints = {IPEndPoint(IPAddress::IPv4Localhost(), 0)};
  endpoints[0].metadata.supported_protocol_alpns = {"unknown"};
  // Add a final authority endpoint (no protocols specified) at the end.
  endpoints[1].ip_endpoints = {IPEndPoint(IPAddress::IPv4Localhost(), 0)};
  host_resolver_->rules()->AddRule(
      kDefaultServerHostName,
      MockHostResolverBase::RuleResolver::RuleResult(
          std::move(endpoints),
          /*aliases=*/base::flat_set<std::string>{kDefaultServerHostName}));
  Initialize();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  RequestBuilder builder(this);
  builder.quic_version = quic::ParsedQuicVersion::Unsupported();
  builder.require_dns_https_alpn = true;
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_THAT(callback_.WaitForResult(),
              IsError(ERR_DNS_NO_MATCHING_SUPPORTED_ALPN));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));
}

// DNS provides multiple endpoints, but the first endpoint lacks QUIC ALPN
// support (e.g. "h2"). The job must skip the first endpoint and connect to the
// second usable endpoint.
TEST_P(QuicSessionPoolAsyncDnsJobTest, SkipsEndpointsWithoutAlpn) {
  quic_params_->supported_versions = {version_};
  std::vector<HostResolverEndpointResult> endpoints(2);
  endpoints[0].ip_endpoints = {IPEndPoint(IPAddress(192, 0, 2, 1), 443)};
  endpoints[0].metadata.supported_protocol_alpns = {"h2"};

  endpoints[1].ip_endpoints = {IPEndPoint(IPAddress(192, 0, 2, 2), 443)};
  endpoints[1].metadata.supported_protocol_alpns = {
      quic::AlpnForVersion(version_)};

  host_resolver_->rules()->AddRule(
      kDefaultServerHostName,
      MockHostResolverBase::RuleResolver::RuleResult(
          std::move(endpoints),
          /*aliases=*/base::flat_set<std::string>{kDefaultServerHostName}));

  Initialize();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  builder.quic_version = quic::ParsedQuicVersion::Unsupported();
  builder.require_dns_https_alpn = true;

  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  QuicChromiumClientSession* session = GetActiveSession(
      kDefaultDestination, PRIVACY_MODE_DISABLED, NetworkAnonymizationKey(),
      ProxyChain::Direct(), SessionUsage::kDestination,
      /*require_dns_https_alpn=*/true);
  ASSERT_TRUE(session);
  IPEndPoint peer_address;
  EXPECT_THAT(session->GetDefaultSocket()->GetPeerAddress(&peer_address),
              IsOk());
  EXPECT_EQ(peer_address, IPEndPoint(IPAddress(192, 0, 2, 2), 443));

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// DNS fails asynchronously. The job must fail with the resolver's error.
TEST_P(QuicSessionPoolAsyncDnsJobTest, DnsFailureAsync) {
  host_resolver_->rules()->AddSimulatedFailure(kDefaultServerHostName);
  Initialize();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));

  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_NAME_NOT_RESOLVED));
  ASSERT_TRUE(host_resolution_callback.have_result());
  EXPECT_THAT(host_resolution_callback.WaitForResult(),
              IsError(ERR_NAME_NOT_RESOLVED));
}

// DNS fails synchronously. The request must fail without becoming pending.
TEST_P(QuicSessionPoolAsyncDnsJobTest, DnsFailureSync) {
  host_resolver_->set_synchronous_mode(true);
  host_resolver_->rules()->AddSimulatedFailure(kDefaultServerHostName);
  Initialize();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_NAME_NOT_RESOLVED));

  TestCompletionCallback host_resolution_callback;
  EXPECT_FALSE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
}

// The request's initial priority must reach the resolver, and a priority
// change while resolution is in flight must be forwarded to it.
TEST_P(QuicSessionPoolAsyncDnsJobTest, PriorityReachesResolver) {
  host_resolver_->set_ondemand_mode(true);
  Initialize();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  builder.priority = MAXIMUM_PRIORITY;
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  EXPECT_EQ(MAXIMUM_PRIORITY, host_resolver_->last_request_priority());
  const size_t resolver_request_id = host_resolver_->last_id();
  EXPECT_EQ(MAXIMUM_PRIORITY,
            host_resolver_->request_priority(resolver_request_id));

  builder.request.SetPriority(LOWEST);
  EXPECT_EQ(LOWEST, host_resolver_->request_priority(resolver_request_id));

  host_resolver_->ResolveAllPending();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// Regression test for reentrant request addition: the host resolution
// notification for a failing job reenters the pool and adds a new request to
// the same job. The late-added request must not be promised the already-fired
// one-shot signals and must complete with the job's error.
TEST_P(QuicSessionPoolAsyncDnsJobTest, ReentrantAddRequestToFailedJob) {
  host_resolver_->rules()->AddSimulatedFailure(kDefaultServerHostName);
  Initialize();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  std::unique_ptr<RequestBuilder> builder2;
  TestCompletionCallback callback2;
  bool reentrant_callback_ran = false;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      base::BindLambdaForTesting([&](int rv) {
        EXPECT_THAT(rv, IsError(ERR_NAME_NOT_RESOLVED));
        // Reenter the pool and add a second request to the same job.
        builder2 = std::make_unique<RequestBuilder>(this);
        builder2->callback = callback2.callback();
        EXPECT_THAT(builder2->CallRequest(), IsError(ERR_IO_PENDING));
        // The one-shot signals have already fired or can no longer fire; the
        // late-added request must not wait on either.
        TestCompletionCallback stale_callback;
        EXPECT_FALSE(
            builder2->request.WaitForHostResolution(stale_callback.callback()));
        EXPECT_FALSE(builder2->request.WaitForQuicSessionCreation(
            stale_callback.callback()));
        reentrant_callback_ran = true;
      })));

  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_NAME_NOT_RESOLVED));
  EXPECT_TRUE(reentrant_callback_ran);
  EXPECT_THAT(callback2.WaitForResult(), IsError(ERR_NAME_NOT_RESOLVED));
}

// Regression test for reentrant request addition while the job is connecting:
// the host resolution notification reenters the pool and adds a new request
// to the same job. The late-added request must not be promised the host
// resolution signal, and its session creation expectation must be consistent
// with the job's state.
TEST_P(QuicSessionPoolAsyncDnsJobTest, ReentrantAddRequestToConnectingJob) {
  host_resolver_->set_ondemand_mode(true);
  Initialize();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  std::unique_ptr<RequestBuilder> builder2;
  TestCompletionCallback callback2;
  TestCompletionCallback creation_callback2;
  bool reentrant_callback_ran = false;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      base::BindLambdaForTesting([&](int rv) {
        builder2 = std::make_unique<RequestBuilder>(this);
        builder2->callback = callback2.callback();
        if (async_quic_session()) {
          // Session creation is still in flight; the new request joins the
          // job and is promised only the session creation signal.
          EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
          EXPECT_THAT(builder2->CallRequest(), IsError(ERR_IO_PENDING));
          TestCompletionCallback stale_callback;
          EXPECT_FALSE(builder2->request.WaitForHostResolution(
              stale_callback.callback()));
          EXPECT_TRUE(builder2->request.WaitForQuicSessionCreation(
              creation_callback2.callback()));
        } else {
          // The attempt completed synchronously after resolution, so the
          // session is already active and the new request uses it directly.
          EXPECT_THAT(rv, IsOk());
          EXPECT_THAT(builder2->CallRequest(), IsOk());
        }
        reentrant_callback_ran = true;
      })));

  host_resolver_->ResolveAllPending();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_TRUE(reentrant_callback_ran);
  if (async_quic_session()) {
    EXPECT_THAT(creation_callback2.WaitForResult(), IsOk());
    EXPECT_THAT(callback2.WaitForResult(), IsOk());
  }

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());
  std::unique_ptr<HttpStream> stream2 = CreateStream(&builder2->request);
  EXPECT_TRUE(stream2.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// Regression test for reentrant request cancellation/destruction during host
// resolution. When the callback to WaitForHostResolution destroys its own
// request (and it was the last request), the job is destroyed. The job must
// handle its own destruction gracefully without UAF or memory safety
// violations.
TEST_P(QuicSessionPoolAsyncDnsJobTest, ReentrantRemoveLastRequest) {
  host_resolver_->set_ondemand_mode(true);
  Initialize();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  auto builder = std::make_unique<RequestBuilder>(this);
  builder->callback = base::DoNothing();
  EXPECT_THAT(builder->CallRequest(), IsError(ERR_IO_PENDING));

  base::RunLoop run_loop;
  bool reentrant_callback_ran = false;
  EXPECT_TRUE(builder->request.WaitForHostResolution(
      base::BindLambdaForTesting([&](int rv) {
        reentrant_callback_ran = true;
        builder.reset();
        run_loop.Quit();
      })));

  host_resolver_->ResolveAllPending();
  run_loop.Run();
  EXPECT_TRUE(reentrant_callback_ran);
}

// Regression test for reentrant request cancellation/destruction during session
// creation notification.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       ReentrantRemoveRequestOnSessionCreation) {
  if (!async_quic_session()) {
    return;
  }
  host_resolver_->set_ondemand_mode(true);
  Initialize();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  auto builder = std::make_unique<RequestBuilder>(this);
  builder->callback = base::DoNothing();
  EXPECT_THAT(builder->CallRequest(), IsError(ERR_IO_PENDING));

  base::RunLoop run_loop;
  bool reentrant_callback_ran = false;
  EXPECT_TRUE(builder->request.WaitForQuicSessionCreation(
      base::BindLambdaForTesting([&](int rv) {
        reentrant_callback_ran = true;
        builder.reset();
        run_loop.Quit();
      })));

  host_resolver_->ResolveAllPending();
  run_loop.Run();
  EXPECT_TRUE(reentrant_callback_ran);
}

// A crypto-ready partial update with a usable endpoint starts connecting
// before the resolver finishes. Session establishment completes without
// further asynchronous steps when session creation is synchronous.
TEST_P(QuicSessionPoolAsyncDnsJobTest, PartialResultSessionEstablishmentSync) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    // Session creation is asynchronous, so the update alone cannot complete
    // the request.
    EXPECT_FALSE(callback_.have_result());
  } else {
    // The attempt completed synchronously inside the update.
    EXPECT_TRUE(callback_.have_result());
  }
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  // The job completed without the resolver finishing, destroying the
  // resolver request.
  EXPECT_FALSE(endpoint_request);

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// A crypto-ready partial update starts an attempt whose crypto handshake
// completes asynchronously. The host resolution signal fires at attempt
// start with ERR_IO_PENDING, before the resolver finishes.
TEST_P(QuicSessionPoolAsyncDnsJobTest, PartialResultSessionEstablishmentAsync) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  } else {
    EXPECT_FALSE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  // An attempt started before the resolver finished.
  ASSERT_TRUE(host_resolution_callback.have_result());
  EXPECT_THAT(host_resolution_callback.WaitForResult(),
              IsError(ERR_IO_PENDING));
  EXPECT_TRUE(endpoint_request);
  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  // The job completed without the resolver finishing.
  EXPECT_FALSE(endpoint_request);

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// The host resolution signal fires once, at attempt start. The resolver
// finishing afterwards must not fire it again. A second fire would run an
// already-consumed one-shot callback and crash.
TEST_P(QuicSessionPoolAsyncDnsJobTest, HostResolutionSignalFiresOnce) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  ASSERT_TRUE(host_resolution_callback.have_result());
  EXPECT_THAT(host_resolution_callback.WaitForResult(),
              IsError(ERR_IO_PENDING));

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);
  // The final result neither completed the job nor re-fired the signal.
  EXPECT_FALSE(callback_.have_result());

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();

  EXPECT_FALSE(
      net_log_observer_
          .GetEntriesWithType(
              NetLogEventType::
                  QUIC_SESSION_POOL_ASYNC_DNS_JOB_HOST_RESOLUTION_SIGNALED)
          .empty());
}

// A crypto-ready partial update with no endpoint usable for QUIC keeps the
// job waiting. A later update that adds a usable endpoint starts the
// attempt.
TEST_P(QuicSessionPoolAsyncDnsJobTest, PartialResultWithoutUsableEndpoint) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  // The endpoint only advertises an ALPN unusable for QUIC.
  endpoint_request->add_endpoint(ServiceEndpointBuilder()
                                     .add_v4("192.168.0.1", kDefaultServerPort)
                                     .set_alpns({"h2"})
                                     .endpoint());
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();
  EXPECT_FALSE(host_resolution_callback.have_result());
  EXPECT_FALSE(callback_.have_result());

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.2"));
  endpoint_request->CallOnServiceEndpointsUpdated();
  ASSERT_TRUE(host_resolution_callback.have_result());
  EXPECT_THAT(host_resolution_callback.WaitForResult(),
              IsError(ERR_IO_PENDING));

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// When `require_dns_https_alpn` is true, a fresh crypto-ready partial update
// whose endpoints lack a matching QUIC ALPN fires the host resolution and
// session creation signals with ERR_DNS_NO_MATCHING_SUPPORTED_ALPN while DNS
// is still resolving, so that the caller stops waiting on the job. The job and
// its resolver request stay alive until DNS finishes.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       PartialResultWithoutMatchingAlpnSignalsWhenAlpnRequired) {
  quic_params_->supported_versions = {version_};
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();

  RequestBuilder builder(this);
  builder.quic_version = quic::ParsedQuicVersion::Unsupported();
  builder.require_dns_https_alpn = true;
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  // Simulate A (or AAAA) and HTTPS finishing where HTTPS only advertises "h2"
  // (or no HTTPS record was returned), while the other address family query is
  // still in flight.
  endpoint_request->add_endpoint(ServiceEndpointBuilder()
                                     .add_v4(kIpv4Addr1, kDefaultServerPort)
                                     .set_alpns({"h2"})
                                     .endpoint());
  endpoint_request->add_endpoint(ServiceEndpointBuilder()
                                     .add_v4(kIpv4Addr1, kDefaultServerPort)
                                     .endpoint());
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  // Both signals fire inside the partial update.
  ASSERT_TRUE(host_resolution_callback.have_result());
  EXPECT_THAT(host_resolution_callback.WaitForResult(),
              IsError(ERR_DNS_NO_MATCHING_SUPPORTED_ALPN));
  if (async_quic_session()) {
    ASSERT_TRUE(creation_callback.have_result());
    EXPECT_THAT(creation_callback.WaitForResult(),
                IsError(ERR_DNS_NO_MATCHING_SUPPORTED_ALPN));
  }
  EXPECT_FALSE(builder.request.dns_resolution_start_time().is_null());
  EXPECT_FALSE(builder.request.dns_resolution_end_time().is_null());

  // The job does not complete, and keeps the resolver request alive.
  EXPECT_FALSE(callback_.have_result());
  ASSERT_TRUE(endpoint_request);

  // A request that joins the job after the signals is told right away that no
  // QUIC endpoint is usable, and is not promised either signal.
  TestCompletionCallback callback2;
  RequestBuilder builder2(this);
  builder2.quic_version = quic::ParsedQuicVersion::Unsupported();
  builder2.require_dns_https_alpn = true;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_EQ(builder2.request.last_attempt_failure(),
            ERR_DNS_NO_MATCHING_SUPPORTED_ALPN);
  TestCompletionCallback host_resolution_callback2;
  EXPECT_FALSE(builder2.request.WaitForHostResolution(
      host_resolution_callback2.callback()));
  TestCompletionCallback creation_callback2;
  EXPECT_FALSE(builder2.request.WaitForQuicSessionCreation(
      creation_callback2.callback()));

  // A later update from the remaining address family query does not fire the
  // signals again.
  endpoint_request->add_endpoint(ServiceEndpointBuilder()
                                     .add_v6("2001:db8::1", kDefaultServerPort)
                                     .set_alpns({"h2"})
                                     .endpoint());
  endpoint_request->CallOnServiceEndpointsUpdated();
  EXPECT_FALSE(callback_.have_result());
  ASSERT_TRUE(endpoint_request);

  // The job completes when DNS finishes.
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);
  ASSERT_TRUE(callback_.have_result());
  EXPECT_THAT(callback_.WaitForResult(),
              IsError(ERR_DNS_NO_MATCHING_SUPPORTED_ALPN));
  ASSERT_TRUE(callback2.have_result());
  EXPECT_THAT(callback2.WaitForResult(),
              IsError(ERR_DNS_NO_MATCHING_SUPPORTED_ALPN));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination, PRIVACY_MODE_DISABLED,
                                NetworkAnonymizationKey(), ProxyChain::Direct(),
                                SessionUsage::kDestination,
                                /*require_dns_https_alpn=*/true));
}

// A partial update that is not crypto ready does not start an attempt even
// when a usable endpoint is visible.
TEST_P(QuicSessionPoolAsyncDnsJobTest, PartialResultNotCryptoReady) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request->CallOnServiceEndpointsUpdated();
  EXPECT_FALSE(host_resolution_callback.have_result());
  EXPECT_FALSE(callback_.have_result());

  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();
  ASSERT_TRUE(host_resolution_callback.have_result());
  EXPECT_THAT(host_resolution_callback.WaitForResult(),
              IsError(ERR_IO_PENDING));

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// A resolver error arriving after an attempt started must not fail the job.
// The attempt succeeds and the request gets a session.
TEST_P(QuicSessionPoolAsyncDnsJobTest, LateResolverErrorIgnoredAttemptOk) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();
  EXPECT_THAT(host_resolution_callback.WaitForResult(),
              IsError(ERR_IO_PENDING));

  endpoint_request->CallOnServiceEndpointRequestFinished(ERR_NAME_NOT_RESOLVED);
  // The resolver error did not fail the job.
  EXPECT_FALSE(callback_.have_result());

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// A resolver error arriving after an attempt started must not fail the job.
// When the attempt then fails, the job fails with the attempt's error, not
// the resolver's.
TEST_P(QuicSessionPoolAsyncDnsJobTest, LateResolverErrorIgnoredAttemptFails) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // The session is closed before the handshake makes progress, so no write
  // is expected.
  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();
  EXPECT_THAT(host_resolution_callback.WaitForResult(),
              IsError(ERR_IO_PENDING));

  endpoint_request->CallOnServiceEndpointRequestFinished(ERR_NAME_NOT_RESOLVED);
  EXPECT_FALSE(callback_.have_result());

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  // Fail the attempt by closing the session mid handshake.
  GetPendingSession(kDefaultDestination)
      ->CloseSessionOnError(ERR_CONNECTION_REFUSED, quic::QUIC_INTERNAL_ERROR,
                            quic::ConnectionCloseBehavior::SILENT_CLOSE);
  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_CONNECTION_REFUSED));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// A crypto-ready partial update that matches an existing session by IP
// completes the job by pooling, without any attempt and before the resolver
// finishes.
TEST_P(QuicSessionPoolAsyncDnsJobTest, IpPoolingOnPartialResult) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  endpoint_request1->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request1->CompleteStartAsynchronously(OK);
  InitializeWithFakeResolver();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  // Establish a session to pool against.
  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();
  const url::SchemeHostPort server2(url::kHttpsScheme, kServer2HostName,
                                    kDefaultServerPort);
  // Scoped to the second job. The first job recorded its own entries.
  base::HistogramTester histograms;
  RequestBuilder builder2(this);
  builder2.destination = server2;
  builder2.url = GURL(kServer2Url);
  TestCompletionCallback callback2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder2.request.WaitForHostResolution(
      host_resolution_callback.callback()));

  endpoint_request2->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointsUpdated();

  // The job pooled to the existing session inside the update, without an
  // attempt and before the resolver finished.
  EXPECT_TRUE(callback2.have_result());
  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_THAT(host_resolution_callback.WaitForResult(), IsOk());
  EXPECT_FALSE(endpoint_request2);
  EXPECT_TRUE(HasActiveSession(server2));

  std::unique_ptr<HttpStream> stream2 = CreateStream(&builder2.request);
  EXPECT_TRUE(stream2.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();

  histograms.ExpectUniqueSample("Net.QuicSession.AsyncDnsJob.SuccessSource",
                                static_cast<int>(SuccessSource::kIpPooling), 1);
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobSucceeded", 0, 1);
  histograms.ExpectTotalCount(
      "Net.QuicSession.AsyncDnsJob.SuccessfulAttemptElapsedTime."
      "FinalDnsResult",
      0);
  histograms.ExpectTotalCount(
      "Net.QuicSession.AsyncDnsJob.SuccessfulAttemptElapsedTime."
      "JobSuccessWithDnsInFlight",
      0);
}

// A priority change made after an attempt started but while resolution is
// still in flight reaches the resolver. Changes after the resolver finished
// do not.
TEST_P(QuicSessionPoolAsyncDnsJobTest, PriorityChangeWhileAttemptInFlight) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  builder.priority = MAXIMUM_PRIORITY;
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_EQ(MAXIMUM_PRIORITY, endpoint_request->priority());

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  // The attempt started but resolution is still in flight.
  builder.request.SetPriority(LOWEST);
  EXPECT_EQ(LOWEST, endpoint_request->priority());

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);
  builder.request.SetPriority(HIGHEST);
  EXPECT_EQ(LOWEST, endpoint_request->priority());

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// An IP pooling miss is recorded for the first checked endpoints only.
// Later updates do not add miss entries, and a pooling hit is still
// recorded.
TEST_P(QuicSessionPoolAsyncDnsJobTest, IpPoolingMissRecordedOnce) {
  constexpr std::string_view kHistogram =
      "Net.QuicSession.FindMatchingIpSessionResult";

  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  endpoint_request1->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request1->CompleteStartAsynchronously(OK);
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  // Establish a session to pool against.
  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  client_maker_.Reset();
  MockQuicData socket_data2(version_);
  socket_data2.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data2.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data2.AddSocketDataToFactory(socket_factory_.get());
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  base::HistogramTester histograms;

  // A second job whose endpoint does not match the existing session by IP.
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();
  const url::SchemeHostPort server2(url::kHttpsScheme, kServer2HostName,
                                    kDefaultServerPort);
  RequestBuilder builder2(this);
  builder2.destination = server2;
  builder2.url = GURL(kServer2Url);
  TestCompletionCallback callback2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));
  TestCompletionCallback creation_callback2;
  if (async_quic_session()) {
    EXPECT_TRUE(builder2.request.WaitForQuicSessionCreation(
        creation_callback2.callback()));
  }

  endpoint_request2->set_endpoints({MakeUsableV6Endpoint("2001:db8::1")});
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointsUpdated();

  // The miss was recorded once per address family list of the endpoint.
  // The recorded sample is CAN_POOL_BUT_DIFFERENT_IP.
  histograms.ExpectTotalCount(kHistogram, 2);
  histograms.ExpectBucketCount(kHistogram, /*sample=*/1, 2);

  // Further updates and the final result do not add miss entries.
  endpoint_request2->set_endpoints(
      {MakeUsableDualEndpoint("2001:db8::1", "10.0.0.1")});
  endpoint_request2->CallOnServiceEndpointsUpdated();
  histograms.ExpectTotalCount(kHistogram, 2);
  endpoint_request2->CallOnServiceEndpointRequestFinished(OK);
  histograms.ExpectTotalCount(kHistogram, 2);

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback2.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  std::unique_ptr<HttpStream> stream2 = CreateStream(&builder2.request);
  EXPECT_TRUE(stream2.get());

  // A third job whose endpoint matches the first session by IP records a
  // pooling hit.
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request3 =
      fake_resolver_.AddFakeRequest();
  const url::SchemeHostPort server3(url::kHttpsScheme, kServer3HostName,
                                    kDefaultServerPort);
  RequestBuilder builder3(this);
  builder3.destination = server3;
  builder3.url = GURL(kServer3Url);
  TestCompletionCallback callback3;
  builder3.callback = callback3.callback();
  EXPECT_THAT(builder3.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request3->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request3->set_crypto_ready(true);
  endpoint_request3->CallOnServiceEndpointsUpdated();

  // The recorded sample is MATCHING_IP_SESSION_FOUND.
  histograms.ExpectBucketCount(kHistogram, /*sample=*/0, 1);
  EXPECT_THAT(callback3.WaitForResult(), IsOk());
  EXPECT_TRUE(HasActiveSession(server3));

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
  socket_data2.ExpectAllReadDataConsumed();
  socket_data2.ExpectAllWriteDataConsumed();
}

// Regression test for reentrant request addition when the host resolution
// notification fires at attempt start on a partial result. The late-added
// request must not be promised the host resolution signal, and its session
// creation expectation must be consistent with the job's state.
TEST_P(QuicSessionPoolAsyncDnsJobTest, ReentrantAddRequestOnPartialResult) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  std::unique_ptr<RequestBuilder> builder2;
  TestCompletionCallback callback2;
  TestCompletionCallback creation_callback2;
  bool reentrant_callback_ran = false;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      base::BindLambdaForTesting([&](int rv) {
        builder2 = std::make_unique<RequestBuilder>(this);
        builder2->callback = callback2.callback();
        if (async_quic_session()) {
          // Session creation is still in flight; the new request joins the
          // job and is promised only the session creation signal.
          EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
          EXPECT_THAT(builder2->CallRequest(), IsError(ERR_IO_PENDING));
          TestCompletionCallback stale_callback;
          EXPECT_FALSE(builder2->request.WaitForHostResolution(
              stale_callback.callback()));
          EXPECT_TRUE(builder2->request.WaitForQuicSessionCreation(
              creation_callback2.callback()));
        } else {
          // The attempt completed synchronously inside the update, so the
          // session is already active and the new request uses it directly.
          EXPECT_THAT(rv, IsOk());
          EXPECT_THAT(builder2->CallRequest(), IsOk());
        }
        reentrant_callback_ran = true;
      })));

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  EXPECT_TRUE(reentrant_callback_ran);
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  if (async_quic_session()) {
    EXPECT_THAT(creation_callback2.WaitForResult(), IsOk());
    EXPECT_THAT(callback2.WaitForResult(), IsOk());
  }

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());
  std::unique_ptr<HttpStream> stream2 = CreateStream(&builder2->request);
  EXPECT_TRUE(stream2.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// The first candidate fails while its attempt is starting. The connector
// advances to the second candidate, which succeeds.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       SecondCandidateSucceedsAfterAttemptStartFailure) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);

  MockQuicData failing_socket_data(version_);
  failing_socket_data.AddConnect(SYNCHRONOUS, ERR_ADDRESS_IN_USE);
  failing_socket_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(
      MakeUsableEndpoint("192.168.0.1", "192.168.0.2"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  if (async_quic_session()) {
    EXPECT_THAT(host_resolution_callback.WaitForResult(),
                IsError(ERR_IO_PENDING));
    // The first attempt's failed session creation is signaled immediately.
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_ADDRESS_IN_USE));
  } else {
    EXPECT_THAT(host_resolution_callback.WaitForResult(), IsOk());
  }

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  failing_socket_data.ExpectAllReadDataConsumed();
  failing_socket_data.ExpectAllWriteDataConsumed();
  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// The first candidate creates a session whose handshake then fails. The
// connector advances to the second candidate, which succeeds.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       SecondCandidateSucceedsAfterHandshakeFailure) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // The first session is closed before its handshake makes progress, so no
  // write is expected on it.
  MockQuicData failing_socket_data(version_);
  failing_socket_data.AddReadPauseForever();
  failing_socket_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(
      MakeUsableEndpoint("192.168.0.1", "192.168.0.2"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  // The second attempt completes without waiting for its handshake.
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  GetPendingSession(kDefaultDestination)
      ->CloseSessionOnError(ERR_CONNECTION_REFUSED, quic::QUIC_INTERNAL_ERROR,
                            quic::ConnectionCloseBehavior::SILENT_CLOSE);

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_TRUE(HasActiveSession(kDefaultDestination));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  failing_socket_data.ExpectAllReadDataConsumed();
  failing_socket_data.ExpectAllWriteDataConsumed();
  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// Every candidate failed and resolution finished. The job reports the result
// and the error details of the most recently failed attempt, while the initial
// synchronous attempt failure is surfaced via session creation / host
// resolution notification.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       AllCandidatesFailAfterResolutionFinished) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData failing_socket_data(version_);
  failing_socket_data.AddConnect(SYNCHRONOUS, ERR_ADDRESS_IN_USE);
  failing_socket_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data(version_);
  socket_data.AddConnect(SYNCHRONOUS, OK);
  socket_data.AddReadPauseForever();
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(
      MakeUsableEndpoint("192.168.0.1", "192.168.0.2"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(host_resolution_callback.WaitForResult(),
                IsError(ERR_IO_PENDING));
    // The first attempt's failed session creation is signaled immediately.
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_ADDRESS_IN_USE));
  } else {
    // In synchronous session creation mode, the first attempt's synchronous
    // failure is reported via host resolution even though the second candidate
    // is still in flight.
    EXPECT_THAT(host_resolution_callback.WaitForResult(),
                IsError(ERR_ADDRESS_IN_USE));
  }

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);
  if (async_quic_session()) {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }
  // The second attempt is still in flight, so the job did not settle.
  EXPECT_FALSE(callback_.have_result());

  GetPendingSession(kDefaultDestination)
      ->CloseSessionOnError(ERR_CONNECTION_REFUSED,
                            quic::QUIC_PACKET_WRITE_ERROR,
                            quic::ConnectionCloseBehavior::SILENT_CLOSE);

  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_CONNECTION_REFUSED));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));
  // The details come from the second attempt, which had a session. The first
  // attempt failed before creating one, so it has no connection info.
  EXPECT_EQ(builder.net_error_details.connection_info,
            QuicHttpStream::ConnectionInfoFromQuicVersion(version_));

  failing_socket_data.ExpectAllReadDataConsumed();
  failing_socket_data.ExpectAllWriteDataConsumed();
  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// Every candidate fails while creating its session. The first attempt's
// failure is signaled via the session creation callback immediately, while the
// job's final result is the error of the last attempt.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       FirstSessionCreationFailureDeliveredBeforeJobFailure) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData first_socket_data(version_);
  first_socket_data.AddConnect(SYNCHRONOUS, ERR_ADDRESS_IN_USE);
  first_socket_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData second_socket_data(version_);
  second_socket_data.AddConnect(SYNCHRONOUS, ERR_ADDRESS_INVALID);
  second_socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(
      MakeUsableEndpoint("192.168.0.1", "192.168.0.2"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_ADDRESS_INVALID));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));
  if (async_quic_session()) {
    // The first attempt's failure was notified immediately.
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_ADDRESS_IN_USE));
  }

  first_socket_data.ExpectAllReadDataConsumed();
  first_socket_data.ExpectAllWriteDataConsumed();
  second_socket_data.ExpectAllReadDataConsumed();
  second_socket_data.ExpectAllWriteDataConsumed();
}

// The connector runs out of untried candidates while resolution is still in
// flight. The job waits, and a later update that supplies a candidate lets it
// succeed.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       LaterUpdateSuppliesCandidateAfterExhaustion) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData failing_socket_data(version_);
  failing_socket_data.AddReadPauseForever();
  failing_socket_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  EXPECT_THAT(host_resolution_callback.WaitForResult(),
              IsError(ERR_IO_PENDING));
  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  // The only candidate fails. Resolution is still in flight, so running out
  // of candidates is not terminal.
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  GetPendingSession(kDefaultDestination)
      ->CloseSessionOnError(ERR_CONNECTION_REFUSED, quic::QUIC_INTERNAL_ERROR,
                            quic::ConnectionCloseBehavior::SILENT_CLOSE);
  EXPECT_FALSE(callback_.have_result());
  ASSERT_TRUE(endpoint_request);

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.2"));
  endpoint_request->CallOnServiceEndpointsUpdated();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_TRUE(HasActiveSession(kDefaultDestination));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  failing_socket_data.ExpectAllReadDataConsumed();
  failing_socket_data.ExpectAllWriteDataConsumed();
  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// On a partial DNS update, the only candidate fails synchronously while
// starting its attempt. Requests are notified of host resolution / session
// creation failure immediately without waiting for the next DNS update, while
// the job itself waits for the next update and succeeds on the new candidate.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       LaterUpdateSuppliesCandidateAfterSyncAttemptStartFailure) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);

  MockQuicData failing_socket_data(version_);
  failing_socket_data.AddConnect(SYNCHRONOUS, ERR_ADDRESS_IN_USE);
  failing_socket_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  // Even though the job is waiting for further DNS updates, the initial
  // candidate's synchronous failure unblocks host resolution / session creation
  // waiters immediately.
  if (async_quic_session()) {
    EXPECT_THAT(host_resolution_callback.WaitForResult(),
                IsError(ERR_IO_PENDING));
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_ADDRESS_IN_USE));
  } else {
    EXPECT_THAT(host_resolution_callback.WaitForResult(),
                IsError(ERR_ADDRESS_IN_USE));
  }
  EXPECT_FALSE(callback_.have_result());

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.2"));
  endpoint_request->CallOnServiceEndpointsUpdated();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_TRUE(HasActiveSession(kDefaultDestination));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  failing_socket_data.ExpectAllReadDataConsumed();
  failing_socket_data.ExpectAllWriteDataConsumed();
  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// The connector ran out of candidates and the resolver then finished with an
// error and no results. The job reports the failed attempt's result, not the
// resolver's error and not the empty results error.
TEST_P(QuicSessionPoolAsyncDnsJobTest, ResolverErrorAfterExhaustion) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // The session is closed before its handshake makes progress, so no write is
  // expected.
  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  // The only candidate fails, so the connector waits for more results.
  GetPendingSession(kDefaultDestination)
      ->CloseSessionOnError(ERR_CONNECTION_REFUSED, quic::QUIC_INTERNAL_ERROR,
                            quic::ConnectionCloseBehavior::SILENT_CLOSE);
  EXPECT_FALSE(callback_.have_result());
  ASSERT_TRUE(endpoint_request);

  // The resolver drops its results when it fails.
  endpoint_request->set_endpoints({});
  endpoint_request->CallOnServiceEndpointRequestFinished(ERR_NAME_NOT_RESOLVED);

  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_CONNECTION_REFUSED));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));
  EXPECT_EQ(builder.net_error_details.connection_info,
            QuicHttpStream::ConnectionInfoFromQuicVersion(version_));

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// An untried IPv6 candidate is attempted before an IPv4 one, even when the
// IPv4 endpoint comes first. IPv4 is attempted once the IPv6 candidate
// failed.
TEST_P(QuicSessionPoolAsyncDnsJobTest, PrefersIpv6BeforeIpv4) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData failing_socket_data(version_);
  failing_socket_data.AddReadPauseForever();
  failing_socket_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request->add_endpoint(ServiceEndpointBuilder()
                                     .add_v6("2001:db8::1", kDefaultServerPort)
                                     .endpoint());
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  QuicChromiumClientSession* ipv6_session =
      GetPendingSession(kDefaultDestination);
  EXPECT_EQ(ToIPEndPoint(ipv6_session->peer_address()),
            MakeIPEndPoint("2001:db8::1"));

  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  ipv6_session->CloseSessionOnError(
      ERR_CONNECTION_REFUSED, quic::QUIC_INTERNAL_ERROR,
      quic::ConnectionCloseBehavior::SILENT_CLOSE);

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint("192.168.0.1"));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  failing_socket_data.ExpectAllReadDataConsumed();
  failing_socket_data.ExpectAllWriteDataConsumed();
  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// While the secondary slot is empty (before the slow timer fires), a failed
// attempt causes the primary connector to alternate address families on the
// next attempt (IPv6 -> IPv4 -> IPv6), and falls back to the remaining family
// once the alternated-to family is exhausted (IPv6 -> IPv6).
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       AlternatesAddressFamiliesBeforeSlowTimer) {
  static constexpr char kIpv6Addr3[] = "2001:db8::3";

  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData first_ipv6_data(version_);
  first_ipv6_data.AddReadPauseForever();
  first_ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData second_ipv6_data(version_);
  second_ipv6_data.AddReadPauseForever();
  second_ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData third_ipv6_data(version_);
  third_ipv6_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  third_ipv6_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  third_ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(ServiceEndpointBuilder()
                                     .add_v6(kIpv6Addr1, kDefaultServerPort)
                                     .add_v6(kIpv6Addr2, kDefaultServerPort)
                                     .add_v6(kIpv6Addr3, kDefaultServerPort)
                                     .add_v4(kIpv4Addr1, kDefaultServerPort)
                                     .endpoint());
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  // First attempt prefers IPv6 (kIpv6Addr1).
  QuicChromiumClientSession* first_session =
      GetPendingSession(kDefaultDestination);
  ASSERT_TRUE(first_session);
  EXPECT_EQ(ToIPEndPoint(first_session->peer_address()),
            MakeIPEndPoint(kIpv6Addr1));

  // Fail the first IPv6 attempt before the slow timer fires.
  first_session->CloseSessionOnError(
      ERR_CONNECTION_REFUSED, quic::QUIC_INTERNAL_ERROR,
      quic::ConnectionCloseBehavior::SILENT_CLOSE);
  crypto_client_stream_factory_.WaitForStreams(2);

  // Second attempt alternates to IPv4 (kIpv4Addr1) instead of kIpv6Addr2.
  QuicChromiumClientSession* second_session =
      GetPendingSession(kDefaultDestination);
  ASSERT_TRUE(second_session);
  EXPECT_EQ(ToIPEndPoint(second_session->peer_address()),
            MakeIPEndPoint(kIpv4Addr1));

  // Fail the IPv4 attempt before the slow timer fires; the third attempt
  // alternates back to IPv6 (kIpv6Addr2).
  second_session->CloseSessionOnError(
      ERR_CONNECTION_REFUSED, quic::QUIC_INTERNAL_ERROR,
      quic::ConnectionCloseBehavior::SILENT_CLOSE);
  crypto_client_stream_factory_.WaitForStreams(3);

  QuicChromiumClientSession* third_session =
      GetPendingSession(kDefaultDestination);
  ASSERT_TRUE(third_session);
  EXPECT_EQ(ToIPEndPoint(third_session->peer_address()),
            MakeIPEndPoint(kIpv6Addr2));

  // Fail the second IPv6 attempt before the slow timer fires. Although
  // preference flips to IPv4, IPv4 is exhausted, so the fourth attempt falls
  // back to the remaining IPv6 candidate (kIpv6Addr3) and succeeds.
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  third_session->CloseSessionOnError(
      ERR_CONNECTION_REFUSED, quic::QUIC_INTERNAL_ERROR,
      quic::ConnectionCloseBehavior::SILENT_CLOSE);

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv6Addr3));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  first_ipv6_data.ExpectAllReadDataConsumed();
  first_ipv6_data.ExpectAllWriteDataConsumed();
  ipv4_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllWriteDataConsumed();
  second_ipv6_data.ExpectAllReadDataConsumed();
  second_ipv6_data.ExpectAllWriteDataConsumed();
  third_ipv6_data.ExpectAllReadDataConsumed();
  third_ipv6_data.ExpectAllWriteDataConsumed();
}

// An IP that a later update delivers again is not attempted a second time.
// Only one socket is provided, so a second attempt would fail the test.
TEST_P(QuicSessionPoolAsyncDnsJobTest, ClaimedIpEndPointNotRetried) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  GetPendingSession(kDefaultDestination)
      ->CloseSessionOnError(ERR_CONNECTION_REFUSED, quic::QUIC_INTERNAL_ERROR,
                            quic::ConnectionCloseBehavior::SILENT_CLOSE);
  EXPECT_FALSE(callback_.have_result());
  ASSERT_TRUE(endpoint_request);

  // The same IP arrives again under another endpoint.
  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request->CallOnServiceEndpointsUpdated();
  EXPECT_FALSE(callback_.have_result());

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);
  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_CONNECTION_REFUSED));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// Two endpoints carry the same IP with different metadata. The attempt to the
// first of them fails, and the connector attempts the second one, because the
// metadata decides how the handshake runs.
TEST_P(QuicSessionPoolAsyncDnsJobTest, MetadataVariantOfClaimedIpIsAttempted) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  base::HistogramTester histograms;
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);

  // The attempt to the first variant fails while it starts.
  MockQuicData failing_socket_data(version_);
  failing_socket_data.AddConnect(SYNCHRONOUS, ERR_ADDRESS_IN_USE);
  failing_socket_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  // Both endpoints hold the same IP and differ in their ECH config.
  endpoint_request->add_endpoint(ServiceEndpointBuilder()
                                     .add_v4("192.168.0.1", kDefaultServerPort)
                                     .set_alpn(version_)
                                     .set_ech_config_list({1, 2, 3})
                                     .endpoint());
  endpoint_request->add_endpoint(ServiceEndpointBuilder()
                                     .add_v4("192.168.0.1", kDefaultServerPort)
                                     .set_alpn(version_)
                                     .set_ech_config_list({4, 5, 6})
                                     .endpoint());
  endpoint_request->set_crypto_ready(true);
  // Resolution finishes here, so running out of candidates would fail the
  // job instead of leaving it waiting.
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_ADDRESS_IN_USE));
  }
  EXPECT_TRUE(HasActiveSession(kDefaultDestination));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  // Both sockets were used, so the second variant was not skipped.
  failing_socket_data.ExpectAllReadDataConsumed();
  failing_socket_data.ExpectAllWriteDataConsumed();
  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();

  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.SuccessSource",
      static_cast<int>(SuccessSource::kInitialConnectorLaterAttempt), 1);
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobSucceeded", 2, 1);
}

// When an ALTERNATIVE job (quic_version_ known from Alt-Svc,
// require_dns_https_alpn == false) resolves a host that also has a DNS HTTPS
// record without ECH or trust anchor IDs, ServiceEndpointRequest returns both
// the HTTPS ServiceEndpoint (with ALPN metadata) and the fallback A/AAAA
// ServiceEndpoint (with empty metadata). Once QUIC version selection produces
// the same version for both, they produce an identical QUIC handshake, so a
// fast failure on IPv6 advances directly to IPv4 instead of retrying the same
// IPv6 address from the fallback endpoint.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       AlternativeJobDeduplicatesHttpsAndFallbackEndpoints) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  base::HistogramTester histograms;
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);

  // The IPv6 attempt fails immediately.
  MockQuicData failing_v6_socket_data(version_);
  failing_v6_socket_data.AddConnect(SYNCHRONOUS, ERR_ADDRESS_IN_USE);
  failing_v6_socket_data.AddSocketDataToFactory(socket_factory_.get());

  // The next attempt should be to IPv4 (not a duplicate IPv6 attempt).
  MockQuicData v4_socket_data(version_);
  v4_socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  v4_socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  v4_socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  // First endpoint comes from an HTTPS record (ALPN and target_name metadata,
  // no ECH).
  ServiceEndpoint https_endpoint =
      ServiceEndpointBuilder()
          .add_v6("2001:db8::1", kDefaultServerPort)
          .add_v4("192.168.0.1", kDefaultServerPort)
          .set_alpn(version_)
          .endpoint();
  https_endpoint.metadata.target_name = kDefaultServerHostName;
  // Second endpoint is the fallback non-alternative A/AAAA endpoint with empty
  // metadata.
  ServiceEndpoint fallback_endpoint =
      ServiceEndpointBuilder()
          .add_v6("2001:db8::1", kDefaultServerPort)
          .add_v4("192.168.0.1", kDefaultServerPort)
          .endpoint();

  endpoint_request->add_endpoint(https_endpoint);
  endpoint_request->add_endpoint(fallback_endpoint);
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  QuicChromiumClientSession* session = GetActiveSession(kDefaultDestination);
  ASSERT_TRUE(session);
  IPEndPoint peer_address;
  EXPECT_THAT(session->GetDefaultSocket()->GetPeerAddress(&peer_address),
              IsOk());
  EXPECT_EQ(peer_address, MakeIPEndPoint("192.168.0.1"));

  failing_v6_socket_data.ExpectAllReadDataConsumed();
  failing_v6_socket_data.ExpectAllWriteDataConsumed();
  v4_socket_data.ExpectAllReadDataConsumed();
  v4_socket_data.ExpectAllWriteDataConsumed();

  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.SuccessSource",
      static_cast<int>(SuccessSource::kInitialConnectorLaterAttempt), 1);
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobSucceeded", 2, 1);
}

// When an ALTERNATIVE job has an in-flight attempt to a single-IP host that
// resolved both an HTTPS endpoint (without ECH) and a fallback A/AAAA endpoint,
// firing the slow timer after DNS finishes must not cause the secondary
// connector to start a duplicate concurrent attempt to the same IP.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       AlternativeJobSlowTimerDoesNotDuplicateInFlightHttpsEndpoint) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  base::HistogramTester histograms;
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  // Resolver returns an HTTPS endpoint (ALPN metadata, no ECH) and a fallback
  // AAAA endpoint (empty metadata) with the same single IPv6 address.
  endpoint_request->add_endpoint(ServiceEndpointBuilder()
                                     .add_v6("2001:db8::1", kDefaultServerPort)
                                     .set_alpn(version_)
                                     .endpoint());
  endpoint_request->add_endpoint(ServiceEndpointBuilder()
                                     .add_v6("2001:db8::1", kDefaultServerPort)
                                     .endpoint());
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  // The slow timer fires while the primary attempt is still in flight. The
  // secondary connector must recognize that the fallback endpoint maps to the
  // already-claimed candidate and must not start a second socket.
  FastForwardBy(SlowTimerDelay());
  EXPECT_EQ(
      net_log_observer_
          .GetEntriesWithType(
              NetLogEventType::QUIC_SESSION_POOL_ASYNC_DNS_JOB_ATTEMPT_STARTED)
          .size(),
      1u);

  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();

  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.SuccessSource",
      static_cast<int>(SuccessSource::kInitialConnectorFirstAttempt), 1);
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobSucceeded", 1, 1);
}

// An endpoint that matches an existing session by IP arrives after an attempt
// started. The job pools to that session instead of attempting the endpoint,
// and the re-check adds no miss entry to the metric.
TEST_P(QuicSessionPoolAsyncDnsJobTest, IpPoolingCheckedBeforeNextAttempt) {
  constexpr std::string_view kHistogram =
      "Net.QuicSession.FindMatchingIpSessionResult";

  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  endpoint_request1->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request1->CompleteStartAsynchronously(OK);
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  // Establish a session to pool against.
  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  MockQuicData failing_socket_data(version_);
  failing_socket_data.AddConnect(SYNCHRONOUS, ERR_ADDRESS_IN_USE);
  failing_socket_data.AddSocketDataToFactory(socket_factory_.get());

  base::HistogramTester histograms;

  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();
  const url::SchemeHostPort server2(url::kHttpsScheme, kServer2HostName,
                                    kDefaultServerPort);
  RequestBuilder builder2(this);
  builder2.destination = server2;
  builder2.url = GURL(kServer2Url);
  TestCompletionCallback callback2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request2->set_endpoints({MakeUsableV6Endpoint("2001:db8::1")});
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointsUpdated();

  // The miss was recorded once per address family list of the endpoint.
  // The recorded sample is CAN_POOL_BUT_DIFFERENT_IP.
  histograms.ExpectTotalCount(kHistogram, 2);
  histograms.ExpectBucketCount(kHistogram, /*sample=*/1, 2);

  // The matching address arrives after the attempt to 2001:db8::1 started.
  endpoint_request2->set_endpoints(
      {MakeUsableDualEndpoint("2001:db8::1", "192.168.0.1")});
  endpoint_request2->CallOnServiceEndpointsUpdated();

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_TRUE(HasActiveSession(server2));

  // Only the pooling hit was added. The recorded sample is
  // MATCHING_IP_SESSION_FOUND.
  histograms.ExpectTotalCount(kHistogram, 3);
  histograms.ExpectBucketCount(kHistogram, /*sample=*/0, 1);
  histograms.ExpectBucketCount(kHistogram, /*sample=*/1, 2);

  std::unique_ptr<HttpStream> stream2 = CreateStream(&builder2.request);
  EXPECT_TRUE(stream2.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
  failing_socket_data.ExpectAllReadDataConsumed();
  failing_socket_data.ExpectAllWriteDataConsumed();
}

// While an attempt to the first endpoint is in flight, another job activates a
// session matching the second (already-resolved) endpoint. When the first
// attempt fails, EndpointConnector::TryAdvance() re-evaluates the resolved
// endpoints and pools to the newly activated session instead of starting a
// second attempt.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       IpPoolingOnTryAdvanceAfterAttemptFailure) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  ProofVerifyDetailsChromium verify_details2 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details2);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Socket data for `server2`'s first attempt to 10.0.0.1, which will fail mid
  // handshake.
  MockQuicData failing_socket_data(version_);
  failing_socket_data.AddReadPauseForever();
  failing_socket_data.AddSocketDataToFactory(socket_factory_.get());

  // Socket data for `kDefaultDestination`'s attempt to 192.168.0.1, which will
  // succeed while `server2`'s first attempt is still in flight.
  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  // Start request 1 (kDefaultDestination) and request 2 (server2).
  RequestBuilder builder1(this);
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));

  const url::SchemeHostPort server2(url::kHttpsScheme, kServer2HostName,
                                    kDefaultServerPort);
  RequestBuilder builder2(this);
  builder2.destination = server2;
  builder2.url = GURL(kServer2Url);
  TestCompletionCallback callback2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback2;
  if (async_quic_session()) {
    EXPECT_TRUE(builder2.request.WaitForQuicSessionCreation(
        creation_callback2.callback()));
  }

  // Request 2 resolves both 10.0.0.1 and 192.168.0.1 before Request 1 has an
  // active session. Neither endpoint matches yet, so Request 2 starts an
  // attempt to 10.0.0.1.
  endpoint_request2->add_endpoint(MakeUsableEndpoint("10.0.0.1"));
  endpoint_request2->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointRequestFinished(OK);

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback2.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  QuicChromiumClientSession* server2_pending_session =
      GetPendingSession(server2);
  ASSERT_TRUE(server2_pending_session);

  // Now Request 1 resolves 192.168.0.1 and completes its handshake, activating
  // a session on 192.168.0.1 whose certificate covers `server2`.
  TestCompletionCallback creation_callback1;
  if (async_quic_session()) {
    EXPECT_TRUE(builder1.request.WaitForQuicSessionCreation(
        creation_callback1.callback()));
  }
  endpoint_request1->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request1->set_crypto_ready(true);
  endpoint_request1->CallOnServiceEndpointRequestFinished(OK);
  if (async_quic_session()) {
    EXPECT_THAT(creation_callback1.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  ASSERT_TRUE(HasActiveSession(kDefaultDestination));

  base::HistogramTester histograms;

  // Fail Request 2's in-flight attempt to 10.0.0.1. TryAdvance() should pool to
  // the newly active session on 192.168.0.1 without starting a second socket.
  server2_pending_session->CloseSessionOnError(
      ERR_CONNECTION_REFUSED, quic::QUIC_INTERNAL_ERROR,
      quic::ConnectionCloseBehavior::SILENT_CLOSE);

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_TRUE(HasActiveSession(server2));
  std::unique_ptr<QuicChromiumClientSession::Handle> handle1 =
      builder1.request.ReleaseSessionHandle();
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      builder2.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle1);
  ASSERT_TRUE(handle2);
  EXPECT_TRUE(handle2->SharesSameSession(*handle1));
  histograms.ExpectUniqueSample("Net.QuicSession.AsyncDnsJob.SuccessSource",
                                static_cast<int>(SuccessSource::kIpPooling), 1);
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobSucceeded", 1, 1);
  histograms.ExpectUniqueSample("Net.QuicSession.FindMatchingIpSessionResult",
                                /*sample=*/0, 1);

  failing_socket_data.ExpectAllReadDataConsumed();
  failing_socket_data.ExpectAllWriteDataConsumed();
  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// While an attempt to the first endpoint is in flight, an existing session is
// activated for `key_.session_key()` (without matching any resolved IP). When
// the first attempt fails, EndpointConnector::TryAdvance() pools to the active
// session and records `SuccessSource::kActiveSession` and `"completion_reason":
// "active_session"`.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       ActiveSessionPooledOnTryAdvanceAfterAttemptFailure) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  ProofVerifyDetailsChromium verify_details2 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details2);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Socket data for `server2`'s first attempt to 10.0.0.1, which will fail mid
  // handshake.
  MockQuicData failing_socket_data(version_);
  failing_socket_data.AddReadPauseForever();
  failing_socket_data.AddSocketDataToFactory(socket_factory_.get());

  // Socket data for `kDefaultDestination`'s attempt to 192.168.0.1, which will
  // succeed while `server2`'s first attempt is still in flight.
  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  // Start request 1 (kDefaultDestination) and request 2 (server2).
  RequestBuilder builder1(this);
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));

  const url::SchemeHostPort server2(url::kHttpsScheme, kServer2HostName,
                                    kDefaultServerPort);
  RequestBuilder builder2(this);
  builder2.destination = server2;
  builder2.url = GURL(kServer2Url);
  TestCompletionCallback callback2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback2;
  if (async_quic_session()) {
    EXPECT_TRUE(builder2.request.WaitForQuicSessionCreation(
        creation_callback2.callback()));
  }

  // Request 2 resolves 10.0.0.1 and 10.0.0.2 (neither matches 192.168.0.1 by
  // IP), and starts an attempt to 10.0.0.1.
  endpoint_request2->add_endpoint(MakeUsableEndpoint("10.0.0.1", "10.0.0.2"));
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointRequestFinished(OK);

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback2.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  QuicChromiumClientSession* server2_pending_session =
      GetPendingSession(server2);
  ASSERT_TRUE(server2_pending_session);

  // Request 1 resolves 192.168.0.1 and completes its handshake, activating a
  // session on 192.168.0.1.
  TestCompletionCallback creation_callback1;
  if (async_quic_session()) {
    EXPECT_TRUE(builder1.request.WaitForQuicSessionCreation(
        creation_callback1.callback()));
  }
  endpoint_request1->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request1->set_crypto_ready(true);
  endpoint_request1->CallOnServiceEndpointRequestFinished(OK);
  if (async_quic_session()) {
    EXPECT_THAT(creation_callback1.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  ASSERT_TRUE(HasActiveSession(kDefaultDestination));

  // Activate the existing session for `server2`'s session key while the first
  // attempt is in flight.
  quic::OriginFrame frame;
  frame.origins.push_back(base::StrCat({"https://", kServer2HostName}));
  GetActiveSession(kDefaultDestination)->OnOriginFrame(frame);
  QuicSessionPoolPeer::ActivateAndMapSessionToAliasKey(
      pool_.get(), QuicSessionAliasKey(server2, builder2.request.session_key()),
      GetActiveSession(kDefaultDestination));

  base::HistogramTester histograms;

  // Fail Request 2's in-flight attempt to 10.0.0.1. TryAdvance() should pool to
  // the active session without starting a second socket.
  server2_pending_session->CloseSessionOnError(
      ERR_CONNECTION_REFUSED, quic::QUIC_INTERNAL_ERROR,
      quic::ConnectionCloseBehavior::SILENT_CLOSE);

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  std::unique_ptr<QuicChromiumClientSession::Handle> handle1 =
      builder1.request.ReleaseSessionHandle();
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      builder2.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle1);
  ASSERT_TRUE(handle2);
  EXPECT_TRUE(handle2->SharesSameSession(*handle1));
  histograms.ExpectUniqueSample("Net.QuicSession.AsyncDnsJob.SuccessSource",
                                static_cast<int>(SuccessSource::kActiveSession),
                                1);
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobSucceeded", 1, 1);

  auto settled_entries = net_log_observer_.GetEntriesWithType(
      NetLogEventType::QUIC_SESSION_POOL_ASYNC_DNS_JOB_CONNECTOR_SETTLED_JOB);
  ASSERT_FALSE(settled_entries.empty());
  const std::string* completion_reason =
      settled_entries.back().params.FindString("completion_reason");
  ASSERT_TRUE(completion_reason);
  EXPECT_EQ(*completion_reason, "active_session");

  failing_socket_data.ExpectAllReadDataConsumed();
  failing_socket_data.ExpectAllWriteDataConsumed();
  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// While the primary connector's IPv6 attempt is in flight, another job
// activates a session matching the resolved IPv4 endpoint. When the slow timer
// fires, OnSlowTimer() pools to the existing session and cancels the in-flight
// IPv6 attempt instead of starting a secondary attempt.
TEST_P(QuicSessionPoolAsyncDnsJobTest, IpPoolingOnSlowTimer) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  ProofVerifyDetailsChromium verify_details2 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details2);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Socket data for `server2`'s initial IPv6 attempt, which hangs in handshake.
  MockQuicData hanging_ipv6_data(version_);
  hanging_ipv6_data.AddReadPauseForever();
  hanging_ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  // Socket data for `kDefaultDestination`'s attempt to 192.168.0.1, which
  // succeeds before `server2`'s slow timer fires.
  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  // Start request 1 (kDefaultDestination) and request 2 (server2).
  RequestBuilder builder1(this);
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));

  const url::SchemeHostPort server2(url::kHttpsScheme, kServer2HostName,
                                    kDefaultServerPort);
  RequestBuilder builder2(this);
  builder2.destination = server2;
  builder2.url = GURL(kServer2Url);
  TestCompletionCallback callback2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback2;
  if (async_quic_session()) {
    EXPECT_TRUE(builder2.request.WaitForQuicSessionCreation(
        creation_callback2.callback()));
  }

  // Request 2 resolves a dual-stack endpoint before Request 1 has an active
  // session. Request 2 starts an IPv6 attempt and arms the slow timer.
  endpoint_request2->set_endpoints(
      {MakeUsableDualEndpoint("2001:db8::1", "192.168.0.1")});
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointRequestFinished(OK);

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback2.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  QuicChromiumClientSession* server2_pending_session =
      GetPendingSession(server2);
  ASSERT_TRUE(server2_pending_session);

  // Request 1 resolves 192.168.0.1 and completes its handshake, activating a
  // session on 192.168.0.1 whose certificate covers `server2`.
  TestCompletionCallback creation_callback1;
  if (async_quic_session()) {
    EXPECT_TRUE(builder1.request.WaitForQuicSessionCreation(
        creation_callback1.callback()));
  }
  endpoint_request1->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request1->set_crypto_ready(true);
  endpoint_request1->CallOnServiceEndpointRequestFinished(OK);
  if (async_quic_session()) {
    EXPECT_THAT(creation_callback1.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  ASSERT_TRUE(HasActiveSession(kDefaultDestination));

  base::HistogramTester histograms;

  // Firing the slow timer for Request 2 should pool to the active session on
  // 192.168.0.1 and cancel the in-flight IPv6 attempt without starting a
  // secondary attempt.
  FastForwardBy(SlowTimerDelay());

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_TRUE(HasActiveSession(server2));
  EXPECT_FALSE(
      QuicSessionPoolPeer::IsLiveSession(pool_.get(), server2_pending_session));
  std::unique_ptr<QuicChromiumClientSession::Handle> handle1 =
      builder1.request.ReleaseSessionHandle();
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      builder2.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle1);
  ASSERT_TRUE(handle2);
  EXPECT_TRUE(handle2->SharesSameSession(*handle1));
  histograms.ExpectUniqueSample("Net.QuicSession.AsyncDnsJob.SuccessSource",
                                static_cast<int>(SuccessSource::kIpPooling), 1);
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobSucceeded", 1, 1);

  hanging_ipv6_data.ExpectAllReadDataConsumed();
  hanging_ipv6_data.ExpectAllWriteDataConsumed();
  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// When an incremental DNS update mutates an existing ServiceEndpoint in-place
// (e.g. AAAA + HTTPS arrived first, and A arrived later adding ipv4_endpoints
// to the same ServiceEndpoint without increasing GetUsableEndpoints().size()),
// MaybePoolToExistingSession() re-evaluates the endpoint and pools to a
// matching session.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       IpPoolingWhenAddressAddedToExistingServiceEndpoint) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  endpoint_request1->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request1->CompleteStartAsynchronously(OK);
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  ProofVerifyDetailsChromium verify_details2 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details2);

  MockQuicData existing_data(version_);
  existing_data.AddReadPauseForever();
  existing_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  existing_data.AddSocketDataToFactory(socket_factory_.get());

  // Establish an active session on 192.168.0.1.
  RequestBuilder builder1(this);
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  client_maker_.Reset();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Request 2's initial IPv6 attempt will hang in handshake.
  MockQuicData hanging_ipv6_data(version_);
  hanging_ipv6_data.AddReadPauseForever();
  hanging_ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  base::HistogramTester histograms;
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();
  const url::SchemeHostPort server2(url::kHttpsScheme, kServer2HostName,
                                    kDefaultServerPort);
  RequestBuilder builder2(this);
  builder2.destination = server2;
  builder2.url = GURL(kServer2Url);
  TestCompletionCallback callback2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback2;
  if (async_quic_session()) {
    EXPECT_TRUE(builder2.request.WaitForQuicSessionCreation(
        creation_callback2.callback()));
  }

  // First update has 1 ServiceEndpoint with only IPv6.
  endpoint_request2->set_endpoints({MakeUsableV6Endpoint("2001:db8::1")});
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback2.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  EXPECT_EQ(QuicSessionPoolPeer::GetNumLiveSessions(pool_.get()), 2u);
  EXPECT_FALSE(callback2.have_result());

  // Second update adds the IPv4 address (192.168.0.1) to the same
  // ServiceEndpoint (still 1 ServiceEndpoint total).
  endpoint_request2->set_endpoints(
      {MakeUsableDualEndpoint("2001:db8::1", "192.168.0.1")});
  endpoint_request2->CallOnServiceEndpointsUpdated();

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_TRUE(HasActiveSession(server2));
  EXPECT_EQ(QuicSessionPoolPeer::GetNumLiveSessions(pool_.get()), 1u);
  std::unique_ptr<QuicChromiumClientSession::Handle> handle1 =
      builder1.request.ReleaseSessionHandle();
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      builder2.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle1);
  ASSERT_TRUE(handle2);
  EXPECT_TRUE(handle2->SharesSameSession(*handle1));
  histograms.ExpectUniqueSample("Net.QuicSession.AsyncDnsJob.SuccessSource",
                                static_cast<int>(SuccessSource::kIpPooling), 1);
  histograms.ExpectTotalCount("Net.QuicSession.FindMatchingIpSessionResult", 3);
  histograms.ExpectBucketCount("Net.QuicSession.FindMatchingIpSessionResult",
                               /*sample=*/0, 1);
  histograms.ExpectBucketCount("Net.QuicSession.FindMatchingIpSessionResult",
                               /*sample=*/1, 2);

  existing_data.ExpectAllReadDataConsumed();
  existing_data.ExpectAllWriteDataConsumed();
  hanging_ipv6_data.ExpectAllReadDataConsumed();
  hanging_ipv6_data.ExpectAllWriteDataConsumed();
}

// Regression test for reentrant request addition while the connector walks
// its candidates. The late-added request must be promised only the signals
// that can still fire, and must complete with the job's error.
TEST_P(QuicSessionPoolAsyncDnsJobTest, ReentrantAddRequestWhileAdvancing) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData first_socket_data(version_);
  first_socket_data.AddConnect(SYNCHRONOUS, ERR_ADDRESS_IN_USE);
  first_socket_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData second_socket_data(version_);
  second_socket_data.AddConnect(SYNCHRONOUS, ERR_ADDRESS_INVALID);
  second_socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  std::unique_ptr<RequestBuilder> builder2;
  TestCompletionCallback callback2;
  std::unique_ptr<RequestBuilder> builder3;
  TestCompletionCallback callback3;
  base::RunLoop creation_run_loop;
  bool reentrant_callback_ran = false;
  bool reentrant_creation_callback_ran = false;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      base::BindLambdaForTesting([&](int rv) {
        builder2 = std::make_unique<RequestBuilder>(this);
        builder2->callback = callback2.callback();
        TestCompletionCallback stale_callback;
        if (async_quic_session()) {
          // The first attempt is creating its session, so the new request
          // joins the job and is promised only the session creation signal.
          EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
          EXPECT_THAT(builder2->CallRequest(), IsError(ERR_IO_PENDING));
          EXPECT_FALSE(builder2->request.WaitForHostResolution(
              stale_callback.callback()));
          EXPECT_TRUE(builder2->request.WaitForQuicSessionCreation(
              base::BindLambdaForTesting([&](int creation_rv) {
                EXPECT_THAT(creation_rv, IsError(ERR_ADDRESS_IN_USE));
                // Reentrantly add a third request inside the session creation
                // callback, before OnAttemptComplete() / RecordAttemptFailure()
                // has run.
                builder3 = std::make_unique<RequestBuilder>(this);
                builder3->callback = callback3.callback();
                EXPECT_THAT(builder3->CallRequest(), IsError(ERR_IO_PENDING));
                EXPECT_EQ(builder3->request.last_attempt_failure(),
                          ERR_ADDRESS_IN_USE);
                reentrant_creation_callback_ran = true;
                creation_run_loop.Quit();
              })));
        } else {
          // Every candidate already failed, so neither signal can fire for
          // the new request.
          EXPECT_THAT(rv, IsError(ERR_ADDRESS_INVALID));
          EXPECT_THAT(builder2->CallRequest(), IsError(ERR_IO_PENDING));
          EXPECT_FALSE(builder2->request.WaitForHostResolution(
              stale_callback.callback()));
          EXPECT_FALSE(builder2->request.WaitForQuicSessionCreation(
              stale_callback.callback()));
          EXPECT_EQ(builder2->request.last_attempt_failure(),
                    ERR_ADDRESS_INVALID);
        }
        reentrant_callback_ran = true;
      })));

  endpoint_request->add_endpoint(
      MakeUsableEndpoint("192.168.0.1", "192.168.0.2"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_ADDRESS_INVALID));
  EXPECT_TRUE(reentrant_callback_ran);
  EXPECT_THAT(callback2.WaitForResult(), IsError(ERR_ADDRESS_INVALID));
  if (async_quic_session()) {
    creation_run_loop.Run();
    EXPECT_TRUE(reentrant_creation_callback_ran);
    EXPECT_THAT(callback3.WaitForResult(), IsError(ERR_ADDRESS_INVALID));
  }

  first_socket_data.ExpectAllReadDataConsumed();
  first_socket_data.ExpectAllWriteDataConsumed();
  second_socket_data.ExpectAllReadDataConsumed();
  second_socket_data.ExpectAllWriteDataConsumed();
}

// The slow timer fires while the primary connector's IPv6 attempt is in
// flight. The secondary connector attempts IPv4 and succeeds, so the requests
// get its session.
TEST_P(QuicSessionPoolAsyncDnsJobTest, SlowTimerStartsSecondaryThatSucceeds) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  base::HistogramTester histograms;
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // The IPv6 attempt never finishes its handshake.
  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPauseForever();
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  // The primary connector prefers the IPv6 candidate.
  QuicChromiumClientSession* ipv6_session =
      GetPendingSession(kDefaultDestination);
  EXPECT_EQ(ToIPEndPoint(ipv6_session->peer_address()),
            MakeIPEndPoint(kIpv6Addr1));

  // The secondary connector starts an IPv4 attempt when the timer fires.
  FastForwardBy(SlowTimerDelay());
  EXPECT_FALSE(callback_.have_result());
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 2u);

  constexpr base::TimeDelta kTimeUntilSuccess = base::Milliseconds(20);
  FastForwardBy(kTimeUntilSuccess);
  crypto_client_stream_factory_.streams()[1]->NotifySessionZeroRttComplete();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr1));
  // The job is gone, and the primary connector cancelled the attempt it had
  // in flight on the way out. The session that attempt created is closed,
  // not left behind.
  EXPECT_FALSE(HasActiveJob(kDefaultDestination, PRIVACY_MODE_DISABLED));
  EXPECT_FALSE(QuicSessionPoolPeer::IsLiveSession(pool_.get(), ipv6_session));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  ipv4_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllWriteDataConsumed();

  EXPECT_FALSE(
      net_log_observer_
          .GetEntriesWithType(
              NetLogEventType::QUIC_SESSION_POOL_ASYNC_DNS_JOB_SLOW_TIMER_ARMED)
          .empty());
  EXPECT_FALSE(
      net_log_observer_
          .GetEntriesWithType(
              NetLogEventType::QUIC_SESSION_POOL_ASYNC_DNS_JOB_SLOW_TIMER_FIRED)
          .empty());

  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.SuccessSource",
      static_cast<int>(SuccessSource::kSlowTimerConnector), 1);
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobSucceeded", 2, 1);
  histograms.ExpectTimeBucketCount(
      "Net.QuicSession.AsyncDnsJob.SuccessfulAttemptElapsedTime."
      "JobSuccessWithDnsInFlight",
      kTimeUntilSuccess, 1);
  histograms.ExpectTotalCount(
      "Net.QuicSession.AsyncDnsJob.SuccessfulAttemptElapsedTime."
      "FinalDnsResult",
      0);
  histograms.ExpectUniqueTimeSample(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Superseded.First.IPv6",
      SlowTimerDelay() + kTimeUntilSuccess, 1);
  histograms.ExpectTotalCount(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Canceled.First.IPv6", 0);
  histograms.ExpectUniqueTimeSample(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Success.Second.IPv4",
      kTimeUntilSuccess, 1);
}

// The primary connector succeeds after the secondary connector started its
// own attempt. The in-flight attempt of the secondary connector is destroyed.
TEST_P(QuicSessionPoolAsyncDnsJobTest, PrimarySucceedsAfterSecondaryStarted) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  base::HistogramTester histograms;
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  ipv6_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  // The IPv4 attempt never finishes its handshake.
  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  // Both connectors now have an attempt in flight.
  FastForwardBy(SlowTimerDelay());
  EXPECT_FALSE(callback_.have_result());
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 2u);

  // Finish DNS while both attempts are in flight.
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  // Finish the handshake of the attempt the primary connector started.
  crypto_client_stream_factory_.streams()[0]->NotifySessionZeroRttComplete();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv6Addr1));
  // The job is gone, so the secondary connector and the attempt it had in
  // flight are gone with it.
  EXPECT_FALSE(HasActiveJob(kDefaultDestination, PRIVACY_MODE_DISABLED));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  ipv6_data.ExpectAllReadDataConsumed();
  ipv6_data.ExpectAllWriteDataConsumed();

  // The initial connector's first attempt succeeds. The secondary attempt is
  // included in the attempt count, but does not change the source.
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.SuccessSource",
      static_cast<int>(SuccessSource::kInitialConnectorFirstAttempt), 1);
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobSucceeded", 2, 1);
  histograms.ExpectTimeBucketCount(
      "Net.QuicSession.AsyncDnsJob.SuccessfulAttemptElapsedTime."
      "FinalDnsResult",
      SlowTimerDelay(), 1);
  histograms.ExpectTotalCount(
      "Net.QuicSession.AsyncDnsJob.SuccessfulAttemptElapsedTime."
      "JobSuccessWithDnsInFlight",
      0);
  histograms.ExpectUniqueTimeSample(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Success.First.IPv6",
      SlowTimerDelay(), 1);
  histograms.ExpectUniqueTimeSample(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Superseded.Second.IPv4",
      base::TimeDelta(), 1);
  histograms.ExpectTotalCount(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Canceled.Second.IPv4", 0);
}

// The slow timer fires while the primary connector waits for a candidate.
// The secondary slot is filled anyway, so the two candidates a later update
// supplies are attempted at once and the IPv4 one succeeds without waiting
// for the IPv6 one.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       SlowTimerFillsSecondarySlotWhileWaiting) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // The only candidate of the first update fails before the timer fires.
  MockQuicData first_ipv6_data(version_);
  first_ipv6_data.AddReadPause();
  first_ipv6_data.AddRead(ASYNC, ERR_ADDRESS_UNREACHABLE);
  first_ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  // The late IPv6 attempt never finishes its handshake.
  MockQuicData second_ipv6_data(version_);
  second_ipv6_data.AddReadPauseForever();
  second_ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  // The primary connector runs out of candidates while resolution is still in
  // flight, so it waits with nothing in flight.
  first_ipv6_data.Resume();
  EXPECT_FALSE(callback_.have_result());

  // The timer fills the secondary slot even though no attempt is running.
  FastForwardBy(SlowTimerDelay());
  EXPECT_EQ(crypto_client_stream_factory_.streams().size(), 1u);

  // One connector takes the IPv6 candidate and the other takes the IPv4 one,
  // so both attempts run at once.
  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr2));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->CallOnServiceEndpointsUpdated();
  crypto_client_stream_factory_.WaitForStreams(3);
  EXPECT_FALSE(callback_.have_result());

  // The IPv4 attempt finishes its handshake while the IPv6 attempt still
  // hangs.
  crypto_client_stream_factory_.streams()[2]->NotifySessionZeroRttComplete();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr1));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  ipv4_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllWriteDataConsumed();
}

// The slow timer fires while no IPv4 candidate is visible. The secondary
// connector waits, and starts its attempt when a later update supplies one.
TEST_P(QuicSessionPoolAsyncDnsJobTest, SecondaryWaitsForLaterIpv4Candidate) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPauseForever();
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  // The secondary connector has nothing to attempt yet.
  FastForwardBy(SlowTimerDelay());
  EXPECT_FALSE(callback_.have_result());
  EXPECT_EQ(crypto_client_stream_factory_.streams().size(), 1u);

  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->CallOnServiceEndpointsUpdated();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr1));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  ipv4_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllWriteDataConsumed();
}

// Only IPv4 is visible when the primary connector starts, so it attempts
// IPv4. When the slow timer fires the connectors change slots, and the
// connector that moved into the primary slot attempts a late IPv6 candidate.
TEST_P(QuicSessionPoolAsyncDnsJobTest, SlotSwapWhenPrimaryAttemptsIpv4) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  base::HistogramTester histograms;
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // The IPv4 attempt never finishes its handshake.
  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  ipv6_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  QuicChromiumClientSession* ipv4_session =
      GetPendingSession(kDefaultDestination);
  EXPECT_EQ(ToIPEndPoint(ipv4_session->peer_address()),
            MakeIPEndPoint(kIpv4Addr1));

  // The connectors change slots, so the connector created here takes IPv6.
  FastForwardBy(SlowTimerDelay());
  EXPECT_FALSE(callback_.have_result());
  EXPECT_EQ(crypto_client_stream_factory_.streams().size(), 1u);

  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->CallOnServiceEndpointsUpdated();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv6Addr1));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  ipv6_data.ExpectAllReadDataConsumed();
  ipv6_data.ExpectAllWriteDataConsumed();

  EXPECT_FALSE(
      net_log_observer_
          .GetEntriesWithType(
              NetLogEventType::QUIC_SESSION_POOL_ASYNC_DNS_JOB_SLOTS_SWAPPED)
          .empty());

  // The slow timer created the successful connector. Moving it to the primary
  // slot does not change its source.
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.SuccessSource",
      static_cast<int>(SuccessSource::kSlowTimerConnector), 1);
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobSucceeded", 2, 1);
}

// When an attempt fails with ERR_NETWORK_CHANGED while starting, the job fails
// immediately without trying remaining candidates or waiting for DNS to finish.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       NetworkChangeErrorDuringConnectAbortsJob) {
  base::HistogramTester histograms;
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddConnect(SYNCHRONOUS, ERR_NETWORK_CHANGED);
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  EXPECT_EQ(
      builder.request.WaitForQuicSessionCreation(creation_callback.callback()),
      async_quic_session());
  TestCompletionCallback attempt_failure_callback;
  builder.request.WaitForAttemptFailure(attempt_failure_callback.callback());

  // Provide both IPv6 and IPv4 candidates while DNS resolution remains in
  // flight. Only the first candidate should be attempted.
  endpoint_request->add_endpoint(
      MakeUsableDualEndpoint(kIpv6Addr1, kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(host_resolution_callback.WaitForResult(),
                IsError(ERR_IO_PENDING));
    EXPECT_THAT(creation_callback.WaitForResult(),
                IsError(ERR_NETWORK_CHANGED));
  } else {
    EXPECT_THAT(host_resolution_callback.WaitForResult(),
                IsError(ERR_NETWORK_CHANGED));
  }
  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_NETWORK_CHANGED));
  FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(attempt_failure_callback.have_result());
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));

  ipv6_data.ExpectAllReadDataConsumed();
  ipv6_data.ExpectAllWriteDataConsumed();

  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobFailed", 1, 1);
  EXPECT_TRUE(
      net_log_observer_
          .GetEntriesWithType(
              NetLogEventType::
                  QUIC_SESSION_POOL_ASYNC_DNS_JOB_ATTEMPT_FAILURE_SIGNALED)
          .empty());
}

// When DNS resolves synchronously and the first attempt fails with
// ERR_INTERNET_DISCONNECTED, the job fails immediately without trying the
// remaining resolved addresses.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       InternetDisconnectedDuringConnectAbortsJobSyncDns) {
  base::HistogramTester histograms;
  host_resolver_->set_synchronous_mode(true);
  host_resolver_->rules()->AddIPLiteralRule(kDefaultServerHostName,
                                            "192.168.0.1,192.168.0.2", "");
  Initialize();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddConnect(SYNCHRONOUS, ERR_INTERNET_DISCONNECTED);
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  int rv = builder.CallRequest();
  if (async_quic_session()) {
    EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
    EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_INTERNET_DISCONNECTED));
  } else {
    EXPECT_THAT(rv, IsError(ERR_INTERNET_DISCONNECTED));
  }
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();

  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobFailed", 1, 1);
}

// When an in-flight handshake closes with ERR_NETWORK_CHANGED while another
// connector also has an attempt in flight and untried candidates remain, the
// job cancels the other connector and fails immediately with
// ERR_NETWORK_CHANGED.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       NetworkChangeErrorDuringHandshakeCancelsOtherAttemptAndAbortsJob) {
  base::HistogramTester histograms;
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPauseForever();
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback attempt_failure_callback;
  builder.request.WaitForAttemptFailure(attempt_failure_callback.callback());

  endpoint_request->add_endpoint(ServiceEndpointBuilder()
                                     .add_v6(kIpv6Addr1, kDefaultServerPort)
                                     .add_v6(kIpv6Addr2, kDefaultServerPort)
                                     .add_v4(kIpv4Addr1, kDefaultServerPort)
                                     .add_v4(kIpv4Addr2, kDefaultServerPort)
                                     .endpoint());
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  crypto_client_stream_factory_.WaitForStreams(1);
  QuicChromiumClientSession* ipv6_session =
      GetPendingSession(kDefaultDestination);
  ASSERT_NE(ipv6_session, nullptr);

  // Fire the slow timer so the secondary connector starts an IPv4 attempt.
  FastForwardBy(SlowTimerDelay());
  crypto_client_stream_factory_.WaitForStreams(2);

  ipv6_session->CloseSessionOnError(
      ERR_NETWORK_CHANGED,
      quic::QUIC_CONNECTION_MIGRATION_HANDSHAKE_UNCONFIRMED,
      quic::ConnectionCloseBehavior::SILENT_CLOSE);

  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_NETWORK_CHANGED));
  EXPECT_EQ(builder.net_error_details.connection_info,
            QuicHttpStream::ConnectionInfoFromQuicVersion(version_));
  FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(attempt_failure_callback.have_result());
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));

  ipv6_data.ExpectAllReadDataConsumed();
  ipv6_data.ExpectAllWriteDataConsumed();
  ipv4_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllWriteDataConsumed();

  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobFailed", 2, 1);
  histograms.ExpectTotalCount(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Canceled.Second.IPv4", 1);
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptError.First", -ERR_NETWORK_CHANGED,
      1);
  histograms.ExpectTotalCount("Net.QuicSession.AsyncDnsJob.AttemptError.Second",
                              0);
}

// When the secondary connector fails with ERR_NETWORK_CHANGED on the slow timer
// while the primary connector has an attempt in flight, the job cancels the
// primary connector and fails immediately without trying remaining IPv4
// candidates.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       SecondaryConnectorNetworkChangeErrorOnSlowTimerAbortsJob) {
  base::HistogramTester histograms;
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPauseForever();
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddConnect(SYNCHRONOUS, ERR_NETWORK_CHANGED);
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request->add_endpoint(ServiceEndpointBuilder()
                                     .add_v6(kIpv6Addr1, kDefaultServerPort)
                                     .add_v4(kIpv4Addr1, kDefaultServerPort)
                                     .add_v4(kIpv4Addr2, kDefaultServerPort)
                                     .endpoint());
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  crypto_client_stream_factory_.WaitForStreams(1);

  FastForwardBy(SlowTimerDelay());
  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_NETWORK_CHANGED));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));

  ipv6_data.ExpectAllReadDataConsumed();
  ipv6_data.ExpectAllWriteDataConsumed();
  ipv4_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllWriteDataConsumed();

  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobFailed", 2, 1);
  histograms.ExpectTotalCount(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Canceled.First.IPv6", 1);
}

// When an in-flight attempt fails with a non-aborting error and the next
// candidate fails with ERR_NETWORK_CHANGED inside TryAdvance(), the job aborts
// immediately without trying remaining candidates or waiting for DNS.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       NetworkChangeErrorAfterNonAbortingAttemptFailureAbortsJob) {
  base::HistogramTester histograms;
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPauseForever();
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddConnect(SYNCHRONOUS, ERR_NETWORK_CHANGED);
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request->add_endpoint(ServiceEndpointBuilder()
                                     .add_v6(kIpv6Addr1, kDefaultServerPort)
                                     .add_v4(kIpv4Addr1, kDefaultServerPort)
                                     .add_v4(kIpv4Addr2, kDefaultServerPort)
                                     .endpoint());
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  crypto_client_stream_factory_.WaitForStreams(1);
  QuicChromiumClientSession* ipv6_session =
      GetPendingSession(kDefaultDestination);
  ASSERT_NE(ipv6_session, nullptr);

  ipv6_session->CloseSessionOnError(
      ERR_CONNECTION_REFUSED, quic::QUIC_INTERNAL_ERROR,
      quic::ConnectionCloseBehavior::SILENT_CLOSE);

  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_NETWORK_CHANGED));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));

  ipv6_data.ExpectAllReadDataConsumed();
  ipv6_data.ExpectAllWriteDataConsumed();
  ipv4_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllWriteDataConsumed();

  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobFailed", 2, 1);
}

// A fixture with the slow timer disabled through its feature param. The param
// must be settled with the rest of the features, before the task environment
// threads run.
class QuicSessionPoolAsyncDnsJobZeroDelayTest
    : public QuicSessionPoolAsyncDnsJobTest {
 protected:
  QuicSessionPoolAsyncDnsJobZeroDelayTest()
      : QuicSessionPoolAsyncDnsJobTest(EnabledFeatures(),
                                       DisabledFeatures(),
                                       {{features::kAsyncDnsQuicJob, {}},
                                        {features::kAdjustQuicSlowTimerDelay,
                                         {{"QuicSlowTimerDelay", "0ms"}}}}) {}
};

INSTANTIATE_TEST_SUITE_P(All,
                         QuicSessionPoolAsyncDnsJobZeroDelayTest,
                         ::testing::Bool(),
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return info.param ? "AsyncQuicSession"
                                             : "SyncQuicSession";
                         });

// A slow timer delay of zero keeps the job on one connector. Time passing
// changes nothing, and the job still falls back to the next candidate when an
// attempt fails.
TEST_P(QuicSessionPoolAsyncDnsJobZeroDelayTest,
       ZeroSlowTimerDelayKeepsOneConnector) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPause();
  ipv6_data.AddRead(ASYNC, ERR_ADDRESS_UNREACHABLE);
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  // No second connector appears, so the IPv4 candidate stays untried while
  // the IPv6 attempt runs. The delay param is zero in this fixture, so
  // advance past where the default delay would have fired the timer.
  FastForwardBy(features::kQuicSlowTimerDelay.default_value * 2);
  EXPECT_FALSE(callback_.have_result());
  EXPECT_EQ(crypto_client_stream_factory_.streams().size(), 1u);

  // The IPv6 attempt fails, so the connector falls back to IPv4 by itself.
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  ipv6_data.Resume();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr1));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  ipv4_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllWriteDataConsumed();
}

// Both connectors run out of candidates after resolution finished. The job
// fails with the result of the attempt that failed most recently, which the
// secondary connector ran, and not with the result of the primary connector.
TEST_P(QuicSessionPoolAsyncDnsJobTest, BothConnectorsExhaustAfterResolution) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPause();
  ipv6_data.AddRead(ASYNC, ERR_ADDRESS_UNREACHABLE);
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPause();
  ipv4_data.AddRead(ASYNC, ERR_CONNECTION_REFUSED);
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  // The last attempt of the secondary connector fails while it starts.
  MockQuicData second_ipv4_data(version_);
  second_ipv4_data.AddConnect(SYNCHRONOUS, ERR_ADDRESS_INVALID);
  second_ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1, kIpv4Addr2));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  FastForwardBy(SlowTimerDelay());
  EXPECT_EQ(crypto_client_stream_factory_.streams().size(), 2u);

  // The primary connector runs out of IPv6 candidates first. Its attempt
  // fails while its session is in the crypto handshake.
  ipv6_data.Resume();
  EXPECT_FALSE(callback_.have_result());

  // The secondary connector then runs out of IPv4 candidates, and its last
  // attempt fails with a different result.
  ipv4_data.Resume();
  EXPECT_FALSE(callback_.have_result());

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);
  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_ADDRESS_INVALID));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));
}

// The attempt that failed most recently belongs to the primary connector,
// which reported running out of candidates before that failure. The job
// reports that failure and not the result of the connector that reported
// last.
TEST_P(QuicSessionPoolAsyncDnsJobTest, JobFailsWithMostRecentAttemptFailure) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  base::HistogramTester histograms;
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPause();
  ipv6_data.AddRead(ASYNC, ERR_ADDRESS_UNREACHABLE);
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPause();
  ipv4_data.AddRead(ASYNC, ERR_CONNECTION_REFUSED);
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  // The attempt to the late IPv6 candidate fails while it starts, so the
  // primary connector reports nothing about it.
  MockQuicData late_ipv6_data(version_);
  late_ipv6_data.AddConnect(SYNCHRONOUS, ERR_ADDRESS_INVALID);
  late_ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  FastForwardBy(SlowTimerDelay());
  EXPECT_EQ(crypto_client_stream_factory_.streams().size(), 2u);

  // The primary connector reports running out of candidates first, then the
  // secondary connector does.
  ipv6_data.Resume();
  ipv4_data.Resume();
  EXPECT_FALSE(callback_.have_result());

  // A late IPv6 candidate gives the primary connector one more attempt, which
  // fails after both connectors already reported.
  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr2));
  endpoint_request->CallOnServiceEndpointsUpdated();
  EXPECT_FALSE(callback_.have_result());

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);
  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_ADDRESS_INVALID));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));

  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobFailed", 3, 1);
  histograms.ExpectTimeBucketCount("Net.QuicSession.AsyncDnsJob.TimeToFailure",
                                   SlowTimerDelay(), 1);
  histograms.ExpectTotalCount("Net.QuicSession.AsyncDnsJob.SuccessSource", 0);
  histograms.ExpectUniqueTimeSample(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Failure.First.IPv6",
      SlowTimerDelay(), 1);
  histograms.ExpectUniqueTimeSample(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Failure.Second.IPv4",
      base::TimeDelta(), 1);
  histograms.ExpectUniqueTimeSample(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Failure.ThirdOrLater.IPv6",
      base::TimeDelta(), 1);
  // Each failed attempt records its own error under its attempt order. The
  // first two attempts fail with ERR_QUIC_PROTOCOL_ERROR because a socket read
  // error closes the session while the handshake is in progress.
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptError.First",
      -ERR_QUIC_PROTOCOL_ERROR, 1);
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptError.Second",
      -ERR_QUIC_PROTOCOL_ERROR, 1);
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptError.ThirdOrLater",
      -ERR_ADDRESS_INVALID, 1);
}

// An attempt fails after the request received every signal it was promised,
// while the job goes on with another candidate. The failure is reported to the
// request once, and the job still succeeds with the other candidate.
TEST_P(QuicSessionPoolAsyncDnsJobTest, AttemptFailureAfterSignalsIsReported) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // The first attempt fails during its crypto handshake.
  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPause();
  ipv6_data.AddRead(ASYNC, ERR_ADDRESS_UNREACHABLE);
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  EXPECT_EQ(
      builder.request.WaitForQuicSessionCreation(creation_callback.callback()),
      async_quic_session());
  TestCompletionCallback attempt_failure_callback;
  builder.request.WaitForAttemptFailure(attempt_failure_callback.callback());

  endpoint_request->add_endpoint(
      MakeUsableDualEndpoint(kIpv6Addr1, kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  EXPECT_THAT(host_resolution_callback.WaitForResult(),
              IsError(ERR_IO_PENDING));
  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(attempt_failure_callback.have_result());

  // The IPv6 attempt fails and the job moves on to the IPv4 candidate. The
  // read error closes the session during its handshake. The failure is
  // reported without waiting for any timer.
  ipv6_data.Resume();
  FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(attempt_failure_callback.have_result());
  EXPECT_THAT(attempt_failure_callback.WaitForResult(),
              IsError(ERR_QUIC_PROTOCOL_ERROR));
  EXPECT_FALSE(callback_.have_result());

  crypto_client_stream_factory_.WaitForStreams(2);
  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr1));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_NE(stream, nullptr);

  ipv6_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllWriteDataConsumed();

  auto entries = net_log_observer_.GetEntriesWithType(
      NetLogEventType::
          QUIC_SESSION_POOL_ASYNC_DNS_JOB_ATTEMPT_FAILURE_SIGNALED);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(GetIntegerValueFromParams(entries[0], "net_error"),
            ERR_QUIC_PROTOCOL_ERROR);
}

// A request's attempt failure callback destroys another request of the same
// job. The destroyed request is skipped without a use-after-free.
TEST_P(QuicSessionPoolAsyncDnsJobTest, ReentrantRemoveRequestOnAttemptFailure) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPause();
  ipv6_data.AddRead(ASYNC, ERR_ADDRESS_UNREACHABLE);
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  auto builder1 = std::make_unique<RequestBuilder>(this);
  builder1->callback = base::DoNothing();
  EXPECT_THAT(builder1->CallRequest(), IsError(ERR_IO_PENDING));
  auto builder2 = std::make_unique<RequestBuilder>(this);
  builder2->callback = base::DoNothing();
  EXPECT_THAT(builder2->CallRequest(), IsError(ERR_IO_PENDING));

  // Whichever request is notified first destroys the other one.
  int notified_count = 0;
  builder1->request.WaitForAttemptFailure(base::BindLambdaForTesting([&](int) {
    ++notified_count;
    builder2.reset();
  }));
  builder2->request.WaitForAttemptFailure(base::BindLambdaForTesting([&](int) {
    ++notified_count;
    builder1.reset();
  }));

  endpoint_request->add_endpoint(
      MakeUsableDualEndpoint(kIpv6Addr1, kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();
  FastForwardBy(base::TimeDelta());
  EXPECT_EQ(notified_count, 0);

  ipv6_data.Resume();
  FastForwardBy(base::TimeDelta());
  EXPECT_EQ(notified_count, 1);
  EXPECT_NE(builder1 == nullptr, builder2 == nullptr);
}

// One connector's attempt fails after the signals, and before the posted report
// runs, the other connector's attempt is aborted while the job keeps waiting
// for DNS. The report carries the real failure, not ERR_ABORTED.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       AttemptFailureReportIgnoresLaterAbortedAttempt) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPauseForever();
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  EXPECT_EQ(
      builder.request.WaitForQuicSessionCreation(creation_callback.callback()),
      async_quic_session());
  TestCompletionCallback attempt_failure_callback;
  builder.request.WaitForAttemptFailure(attempt_failure_callback.callback());

  // DNS does not finish, so each connector keeps to its own address family.
  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  EXPECT_THAT(host_resolution_callback.WaitForResult(),
              IsError(ERR_IO_PENDING));
  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  QuicChromiumClientSession* ipv6_session =
      GetPendingSession(kDefaultDestination);
  EXPECT_EQ(ToIPEndPoint(ipv6_session->peer_address()),
            MakeIPEndPoint(kIpv6Addr1));

  // The secondary connector starts an IPv4 attempt when the timer fires.
  FastForwardBy(SlowTimerDelay());
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 2u);

  // Both attempts fail within the same task, so the posted report has not run
  // when the IPv4 attempt is aborted.
  ipv6_session->CloseSessionOnError(
      ERR_CONNECTION_REFUSED, quic::QUIC_INTERNAL_ERROR,
      quic::ConnectionCloseBehavior::SILENT_CLOSE);
  QuicChromiumClientSession* ipv4_session =
      GetPendingSession(kDefaultDestination);
  EXPECT_EQ(ToIPEndPoint(ipv4_session->peer_address()),
            MakeIPEndPoint(kIpv4Addr1));
  ipv4_session->CloseSessionOnError(
      ERR_ABORTED, quic::QUIC_INTERNAL_ERROR,
      quic::ConnectionCloseBehavior::SILENT_CLOSE);
  EXPECT_FALSE(attempt_failure_callback.have_result());

  FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(attempt_failure_callback.have_result());
  EXPECT_THAT(attempt_failure_callback.WaitForResult(),
              IsError(ERR_CONNECTION_REFUSED));
  // The job keeps waiting for DNS.
  EXPECT_FALSE(callback_.have_result());

  auto entries = net_log_observer_.GetEntriesWithType(
      NetLogEventType::
          QUIC_SESSION_POOL_ASYNC_DNS_JOB_ATTEMPT_FAILURE_SIGNALED);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(GetIntegerValueFromParams(entries[0], "net_error"),
            ERR_CONNECTION_REFUSED);
}

// A request joins the job after an attempt failed but before the posted report
// runs. It gets the failure when it joins, and the report delivers it again.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       RequestJoiningBeforeAttemptFailureReportGetsItTwice) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPauseForever();
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder1(this);
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));
  TestCompletionCallback attempt_failure_callback1;
  builder1.request.WaitForAttemptFailure(attempt_failure_callback1.callback());

  // DNS does not finish, so the job keeps waiting after the only candidate
  // fails.
  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();
  FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(attempt_failure_callback1.have_result());

  GetPendingSession(kDefaultDestination)
      ->CloseSessionOnError(ERR_CONNECTION_REFUSED, quic::QUIC_INTERNAL_ERROR,
                            quic::ConnectionCloseBehavior::SILENT_CLOSE);
  EXPECT_FALSE(attempt_failure_callback1.have_result());

  TestCompletionCallback request2_callback;
  RequestBuilder builder2(this);
  builder2.callback = request2_callback.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_EQ(builder2.request.last_attempt_failure(), ERR_CONNECTION_REFUSED);
  TestCompletionCallback attempt_failure_callback2;
  builder2.request.WaitForAttemptFailure(attempt_failure_callback2.callback());

  FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(attempt_failure_callback1.have_result());
  EXPECT_THAT(attempt_failure_callback1.WaitForResult(),
              IsError(ERR_CONNECTION_REFUSED));
  ASSERT_TRUE(attempt_failure_callback2.have_result());
  EXPECT_THAT(attempt_failure_callback2.WaitForResult(),
              IsError(ERR_CONNECTION_REFUSED));
  EXPECT_FALSE(callback_.have_result());
  EXPECT_FALSE(request2_callback.have_result());
}

// The first request notified of an attempt failure destroys both requests and
// then the pool, which destroys the job in the middle of the notification.
// The notification stops without touching the destroyed job.
TEST_P(QuicSessionPoolAsyncDnsJobTest, DestroyJobOnAttemptFailure) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPauseForever();
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  auto builder1 = std::make_unique<RequestBuilder>(this);
  builder1->callback = base::DoNothing();
  EXPECT_THAT(builder1->CallRequest(), IsError(ERR_IO_PENDING));
  auto builder2 = std::make_unique<RequestBuilder>(this);
  builder2->callback = base::DoNothing();
  EXPECT_THAT(builder2->CallRequest(), IsError(ERR_IO_PENDING));

  // Removing every request does not destroy the job, so whichever request is
  // notified first also destroys the pool that owns the job.
  int notified_count = 0;
  auto destroy_all = base::BindLambdaForTesting([&](int) {
    ++notified_count;
    builder1.reset();
    builder2.reset();
    pool_.reset();
  });
  builder1->request.WaitForAttemptFailure(destroy_all);
  builder2->request.WaitForAttemptFailure(destroy_all);

  // DNS does not finish, so the job keeps waiting after the only candidate
  // fails.
  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();
  FastForwardBy(base::TimeDelta());
  EXPECT_EQ(notified_count, 0);

  GetPendingSession(kDefaultDestination)
      ->CloseSessionOnError(ERR_CONNECTION_REFUSED, quic::QUIC_INTERNAL_ERROR,
                            quic::ConnectionCloseBehavior::SILENT_CLOSE);
  FastForwardBy(base::TimeDelta());
  EXPECT_EQ(notified_count, 1);
  EXPECT_EQ(builder1, nullptr);
  EXPECT_EQ(builder2, nullptr);
  EXPECT_EQ(pool_, nullptr);
}

// The first attempt fails before the request received every signal it was
// promised. The signals carry the failure, so it is not reported separately.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       AttemptFailureCarriedBySignalIsNotReportedAgain) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddConnect(SYNCHRONOUS, ERR_ADDRESS_IN_USE);
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  EXPECT_EQ(
      builder.request.WaitForQuicSessionCreation(creation_callback.callback()),
      async_quic_session());
  TestCompletionCallback attempt_failure_callback;
  builder.request.WaitForAttemptFailure(attempt_failure_callback.callback());

  endpoint_request->add_endpoint(
      MakeUsableDualEndpoint(kIpv6Addr1, kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    // The session creation signal carries the failure.
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_ADDRESS_IN_USE));
  } else {
    // The host resolution signal carries the failure.
    EXPECT_THAT(host_resolution_callback.WaitForResult(),
                IsError(ERR_ADDRESS_IN_USE));
  }
  FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(attempt_failure_callback.have_result());

  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_FALSE(attempt_failure_callback.have_result());

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_NE(stream, nullptr);

  EXPECT_THAT(net_log_observer_.GetEntriesWithType(
                  NetLogEventType::
                      QUIC_SESSION_POOL_ASYNC_DNS_JOB_ATTEMPT_FAILURE_SIGNALED),
              testing::IsEmpty());
}

// The last attempt fails after the request received every signal it was
// promised. The job fails with that result, and the failure is not reported
// separately.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       LastAttemptFailureAfterSignalsFailsJobWithoutReport) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPause();
  ipv4_data.AddRead(ASYNC, ERR_CONNECTION_REFUSED);
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  EXPECT_EQ(
      builder.request.WaitForQuicSessionCreation(creation_callback.callback()),
      async_quic_session());
  TestCompletionCallback attempt_failure_callback;
  builder.request.WaitForAttemptFailure(attempt_failure_callback.callback());

  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  EXPECT_THAT(host_resolution_callback.WaitForResult(),
              IsError(ERR_IO_PENDING));
  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  ipv4_data.Resume();
  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_QUIC_PROTOCOL_ERROR));
  FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(attempt_failure_callback.have_result());
  // The job completed in the same task as the failure, which dropped the
  // posted report.
  EXPECT_THAT(net_log_observer_.GetEntriesWithType(
                  NetLogEventType::
                      QUIC_SESSION_POOL_ASYNC_DNS_JOB_ATTEMPT_FAILURE_SIGNALED),
              testing::IsEmpty());
}

// The job completes before the slow timer fires. Time passing afterwards
// starts nothing.
TEST_P(QuicSessionPoolAsyncDnsJobTest, TimeAfterJobCompletionDoesNothing) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv6Addr1));

  // Only one socket is available, so a second attempt would fail this test.
  FastForwardBy(SlowTimerDelay() * 2);
  EXPECT_EQ(crypto_client_stream_factory_.streams().size(), 1u);
  EXPECT_TRUE(HasActiveSession(kDefaultDestination));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// Once both slots are filled, a late IPv4 candidate is attempted by the
// secondary connector, and the secondary connector leaves a visible IPv6
// candidate to the primary connector.
TEST_P(QuicSessionPoolAsyncDnsJobTest, SlotsAreExclusiveAfterSplit) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPause();
  ipv6_data.AddRead(ASYNC, ERR_ADDRESS_UNREACHABLE);
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPause();
  ipv4_data.AddRead(ASYNC, ERR_CONNECTION_REFUSED);
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  // The socket of the next attempt the secondary connector starts.
  MockQuicData second_ipv4_data(version_);
  second_ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  second_ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  second_ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  // The secondary connector has no IPv4 candidate yet.
  FastForwardBy(SlowTimerDelay());
  EXPECT_EQ(crypto_client_stream_factory_.streams().size(), 1u);

  // The primary connector keeps its attempt, so only the secondary connector
  // can take the IPv4 candidate that arrives here.
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->CallOnServiceEndpointsUpdated();
  crypto_client_stream_factory_.WaitForStreams(2);

  // An IPv6 and an IPv4 candidate arrive together, and an attempt to either
  // of them would succeed right away.
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr2));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr2));
  endpoint_request->CallOnServiceEndpointsUpdated();

  // The secondary connector takes the IPv4 candidate and leaves the IPv6 one
  // to the primary connector.
  ipv4_data.Resume();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr2));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  second_ipv4_data.ExpectAllReadDataConsumed();
  second_ipv4_data.ExpectAllWriteDataConsumed();
}

// The initial connector's first session creation fails while its second
// attempt and the slow-timer connector race. The first failure is signaled
// immediately, the slow-timer connector's subsequent session creation does not
// fire the signal a second time, and a request that arrives afterwards is not
// promised the signal.
TEST_P(QuicSessionPoolAsyncDnsJobTest, SessionCreationSignalRace) {
  if (!async_quic_session()) {
    // Requests wait for the session creation signal only when session
    // creation is asynchronous.
    GTEST_SKIP();
  }

  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // The first attempt of the initial connector (IPv6) fails to create its
  // session.
  MockQuicData first_ipv6_data(version_);
  first_ipv6_data.AddConnect(SYNCHRONOUS, ERR_ADDRESS_IN_USE);
  first_ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  // The next attempt of the initial connector alternates to IPv4 and never
  // finishes creating its session. The completer keeps the connect pending; a
  // pending connect result instead would leak the socket, which is owned by
  // the connect callback the mock socket itself holds.
  MockConnectCompleter ipv4_connect_completer;
  MockQuicData ipv4_data(version_);
  ipv4_data.AddConnect(&ipv4_connect_completer);
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  // When the slow timer fires, slots swap because the initial connector is on
  // IPv4, and the new connector takes the second IPv6 candidate.
  MockQuicData second_ipv6_data(version_);
  second_ipv6_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  second_ipv6_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  second_ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  EXPECT_TRUE(
      builder.request.WaitForQuicSessionCreation(creation_callback.callback()));

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr2));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  // The failed creation of the initial connector's first attempt is notified
  // immediately.
  EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_ADDRESS_IN_USE));

  FastForwardBy(SlowTimerDelay());

  // The initial connector is still creating a session, but the signal has
  // already fired and never fires twice.
  RequestBuilder builder2(this);
  TestCompletionCallback callback2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));
  TestCompletionCallback stale_callback;
  EXPECT_FALSE(
      builder2.request.WaitForQuicSessionCreation(stale_callback.callback()));

  // Finish the handshake of the attempt the slow-timer connector started.
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 1u);
  crypto_client_stream_factory_.streams()[0]->NotifySessionZeroRttComplete();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv6Addr2));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());
  std::unique_ptr<HttpStream> stream2 = CreateStream(&builder2.request);
  EXPECT_TRUE(stream2.get());

  second_ipv6_data.ExpectAllReadDataConsumed();
  second_ipv6_data.ExpectAllWriteDataConsumed();

  EXPECT_EQ(
      net_log_observer_
          .GetEntriesWithType(
              NetLogEventType::
                  QUIC_SESSION_POOL_ASYNC_DNS_JOB_SESSION_CREATION_SIGNALED)
          .size(),
      1u);
}

// The job settles on the other connector while the discarded attempt's
// session is mid handshake. Cancelling the attempt closes that session right
// away instead of leaving it behind until its handshake times out.
TEST_P(QuicSessionPoolAsyncDnsJobTest, DiscardedSessionClosedOnSettle) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::COLD_START_WITH_CHLO_SENT);

  // The discarded session sends its first handshake packet and hears nothing
  // back. The close is silent, so the socket sees no other packet.
  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPauseForever();
  ipv6_data.AddWrite(SYNCHRONOUS, ERR_IO_PENDING);
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  QuicChromiumClientSession* ipv6_session =
      GetPendingSession(kDefaultDestination);
  EXPECT_EQ(ToIPEndPoint(ipv6_session->peer_address()),
            MakeIPEndPoint(kIpv6Addr1));

  // The attempt the secondary connector starts finishes its handshake right
  // away, so the job settles while the discarded session is mid handshake.
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::CONFIRM_HANDSHAKE);
  FastForwardBy(SlowTimerDelay());
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr1));

  // No clock moved past any timeout. The discarded session is gone because
  // the cancelled attempt closed it.
  EXPECT_FALSE(QuicSessionPoolPeer::IsLiveSession(pool_.get(), ipv6_session));
  EXPECT_TRUE(HasActiveSession(kDefaultDestination));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());
}

// Cancelling the losing attempt closes its session before the handshake
// completes. The cancellation says nothing about the path, so the server's
// network stats recorded by an earlier session must be kept.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       DiscardedSessionKeepsServerNetworkStats) {
  const url::SchemeHostPort server(url::kHttpsScheme, kDefaultServerHostName,
                                   443);
  ServerNetworkStats stats;
  stats.srtt = base::Milliseconds(50);
  http_server_properties_->SetServerNetworkStats(
      server, NetworkAnonymizationKey(), stats);

  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::COLD_START_WITH_CHLO_SENT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPauseForever();
  ipv6_data.AddWrite(SYNCHRONOUS, ERR_IO_PENDING);
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  QuicChromiumClientSession* ipv6_session =
      GetPendingSession(kDefaultDestination);

  // The IPv4 attempt confirms its handshake right away and wins the race. The
  // IPv6 attempt is cancelled while its session is mid handshake.
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::CONFIRM_HANDSHAKE);
  FastForwardBy(SlowTimerDelay());
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_FALSE(QuicSessionPoolPeer::IsLiveSession(pool_.get(), ipv6_session));

  const ServerNetworkStats* kept_stats =
      http_server_properties_->GetServerNetworkStats(server,
                                                     NetworkAnonymizationKey());
  ASSERT_TRUE(kept_stats);
  EXPECT_EQ(kept_stats->srtt, stats.srtt);

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());
}

// Here the primary connector exhausts IPv6 candidates after DNS finishes and
// attempts the remaining untried IPv4 candidate, succeeding.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       PrimaryConnectorCrossesOverToIPv4AfterDnsCompletes) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // The primary connector's first IPv6 attempt fails when resumed.
  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPause();
  ipv6_data.AddRead(ASYNC, ERR_ADDRESS_UNREACHABLE);
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  // The secondary connector's IPv4 attempt never completes.
  MockQuicData first_ipv4_data(version_);
  first_ipv4_data.AddReadPauseForever();
  first_ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  // The primary connector's crossover attempt to the second IPv4 candidate
  // succeeds immediately.
  MockQuicData second_ipv4_data(version_);
  second_ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  second_ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  second_ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1, kIpv4Addr2));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  // Slow timer fires and secondary connector starts the first IPv4 candidate.
  FastForwardBy(SlowTimerDelay());
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 2u);

  // DNS resolution finishes.
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  // The IPv6 attempt fails. Because DNS is finished and IPv6 is exhausted,
  // the primary connector crosses over and takes the untried second IPv4
  // candidate.
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  ipv6_data.Resume();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr2));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  second_ipv4_data.ExpectAllReadDataConsumed();
  second_ipv4_data.ExpectAllWriteDataConsumed();
}

// The secondary connector exhausts IPv4 candidates after DNS resolution
// finishes and crosses over to attempt an untried IPv6 candidate, succeeding.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       SecondaryConnectorCrossesOverToIPv6AfterDnsCompletes) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  base::HistogramTester histograms;
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // The primary connector's IPv6 attempt to kIpv6Addr1 never completes.
  MockQuicData first_ipv6_data(version_);
  first_ipv6_data.AddReadPauseForever();
  first_ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  // The secondary connector's first IPv4 attempt fails when resumed.
  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPause();
  ipv4_data.AddRead(ASYNC, ERR_CONNECTION_REFUSED);
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  // The secondary connector's crossover attempt to the second IPv6 candidate
  // succeeds immediately.
  MockQuicData second_ipv6_data(version_);
  second_ipv6_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  second_ipv6_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  second_ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request->add_endpoint(ServiceEndpointBuilder()
                                     .add_v6(kIpv6Addr1, kDefaultServerPort)
                                     .add_v6(kIpv6Addr2, kDefaultServerPort)
                                     .endpoint());
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  // Slow timer fires and secondary connector starts IPv4 attempt.
  FastForwardBy(SlowTimerDelay());
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 2u);

  // DNS resolution finishes.
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  // The IPv4 attempt fails. Because DNS is finished and IPv4 is exhausted,
  // the secondary connector crosses over and takes the untried second IPv6
  // candidate.
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  ipv4_data.Resume();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv6Addr2));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  second_ipv6_data.ExpectAllReadDataConsumed();
  second_ipv6_data.ExpectAllWriteDataConsumed();

  // This is a later attempt, but it still belongs to the connector created by
  // the slow timer.
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.SuccessSource",
      static_cast<int>(SuccessSource::kSlowTimerConnector), 1);
  histograms.ExpectUniqueTimeSample(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Superseded.First.IPv6",
      SlowTimerDelay(), 1);
  histograms.ExpectUniqueTimeSample(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Failure.Second.IPv4",
      base::TimeDelta(), 1);
  histograms.ExpectUniqueTimeSample(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Success.ThirdOrLater.IPv6",
      base::TimeDelta(), 1);
  // Only the failed attempt records an error. The superseded and the
  // successful attempts do not.
  histograms.ExpectTotalCount("Net.QuicSession.AsyncDnsJob.AttemptError.First",
                              0);
  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptError.Second",
      -ERR_QUIC_PROTOCOL_ERROR, 1);
  histograms.ExpectTotalCount(
      "Net.QuicSession.AsyncDnsJob.AttemptError.ThirdOrLater", 0);
}

// While DNS resolution is in flight, connectors do not cross over to the
// other family's candidates even if their preferred family is exhausted.
TEST_P(QuicSessionPoolAsyncDnsJobTest, NoCrossoverWhileDnsResolutionInFlight) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // The primary connector's IPv6 attempt fails when resumed.
  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPause();
  ipv6_data.AddRead(ASYNC, ERR_ADDRESS_UNREACHABLE);
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  // The secondary connector's first IPv4 attempt never completes.
  MockQuicData first_ipv4_data(version_);
  first_ipv4_data.AddReadPauseForever();
  first_ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  // The primary connector's crossover attempt once DNS finishes.
  MockQuicData second_ipv4_data(version_);
  second_ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  second_ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  second_ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1, kIpv4Addr2));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  // Slow timer fires and secondary connector starts IPv4 attempt.
  FastForwardBy(SlowTimerDelay());
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 2u);

  // The IPv6 attempt fails while DNS is still in flight.
  ipv6_data.Resume();

  // The primary connector must NOT take kIpv4Addr2 yet because resolution is
  // still in flight. No 3rd stream is created.
  EXPECT_EQ(crypto_client_stream_factory_.streams().size(), 2u);
  EXPECT_FALSE(callback_.have_result());

  // Once DNS resolution completes, the primary connector crosses over to the
  // untried IPv4 candidate.
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr2));

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  second_ipv4_data.ExpectAllReadDataConsumed();
  second_ipv4_data.ExpectAllWriteDataConsumed();
}

}  // namespace

// Verifies that when an existing session becomes active during DNS resolution,
// the job succeeds with SuccessSource::kActiveSession.
TEST_P(QuicSessionPoolAsyncDnsJobTest, ActiveSessionPooledDuringDnsResolution) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  endpoint_request1->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request1->CompleteStartAsynchronously(OK);
  InitializeWithFakeResolver();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();
  const url::SchemeHostPort server2(url::kHttpsScheme, kServer2HostName,
                                    kDefaultServerPort);

  base::HistogramTester histograms;
  RequestBuilder builder2(this);
  builder2.destination = server2;
  builder2.url = GURL(kServer2Url);
  TestCompletionCallback callback2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  quic::OriginFrame frame;
  frame.origins.push_back(base::StrCat({"https://", kServer2HostName}));
  GetActiveSession(kDefaultDestination)->OnOriginFrame(frame);
  ASSERT_EQ(1u,
            GetActiveSession(kDefaultDestination)->received_origins().size());

  test::QuicSessionPoolPeer::ActivateAndMapSessionToAliasKey(
      pool_.get(), QuicSessionAliasKey(server2, builder2.request.session_key()),
      GetActiveSession(kDefaultDestination));

  endpoint_request2->add_endpoint(MakeUsableEndpoint("192.168.0.2"));
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointsUpdated();

  EXPECT_TRUE(callback2.have_result());
  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_NE(pool_->FindExistingSession(builder2.request.session_key(), server2),
            nullptr);

  std::unique_ptr<HttpStream> stream2 = CreateStream(&builder2.request);
  EXPECT_TRUE(stream2.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();

  histograms.ExpectUniqueSample("Net.QuicSession.AsyncDnsJob.SuccessSource",
                                SuccessSource::kActiveSession, 1);
}

// Verifies that endpoints with supported QUIC ALPN but without IP addresses
// are skipped in GetUsableEndpoints.
TEST_P(QuicSessionPoolAsyncDnsJobTest, SkipsEndpointsWithoutIpAddresses) {
  quic_params_->supported_versions = {version_};
  std::vector<HostResolverEndpointResult> endpoints(2);
  endpoints[0].ip_endpoints = {};
  endpoints[0].metadata.supported_protocol_alpns = {
      quic::AlpnForVersion(version_)};

  endpoints[1].ip_endpoints = {IPEndPoint(IPAddress(192, 0, 2, 2), 443)};
  endpoints[1].metadata.supported_protocol_alpns = {
      quic::AlpnForVersion(version_)};

  host_resolver_->rules()->AddRule(
      kDefaultServerHostName,
      MockHostResolverBase::RuleResolver::RuleResult(
          std::move(endpoints),
          /*aliases=*/base::flat_set<std::string>{kDefaultServerHostName}));

  Initialize();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  builder.quic_version = quic::ParsedQuicVersion::Unsupported();
  builder.require_dns_https_alpn = true;

  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  QuicChromiumClientSession* session = GetActiveSession(
      kDefaultDestination, PRIVACY_MODE_DISABLED, NetworkAnonymizationKey(),
      ProxyChain::Direct(), SessionUsage::kDestination,
      /*require_dns_https_alpn=*/true);
  ASSERT_TRUE(session);
  IPEndPoint peer_address;
  EXPECT_THAT(session->GetDefaultSocket()->GetPeerAddress(&peer_address),
              IsOk());
  EXPECT_EQ(peer_address, IPEndPoint(IPAddress(192, 0, 2, 2), 443));

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// Verifies that a job fails when all service endpoints lack IP addresses.
TEST_P(QuicSessionPoolAsyncDnsJobTest, FailsWhenEndpointsLackIpAddresses) {
  quic_params_->supported_versions = {version_};
  std::vector<HostResolverEndpointResult> endpoints(1);
  endpoints[0].ip_endpoints = {};
  endpoints[0].metadata.supported_protocol_alpns = {
      quic::AlpnForVersion(version_)};

  host_resolver_->rules()->AddRule(
      kDefaultServerHostName,
      MockHostResolverBase::RuleResolver::RuleResult(
          std::move(endpoints),
          /*aliases=*/base::flat_set<std::string>{kDefaultServerHostName}));

  Initialize();

  RequestBuilder builder(this);
  builder.quic_version = quic::ParsedQuicVersion::Unsupported();
  builder.require_dns_https_alpn = true;

  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_THAT(callback_.WaitForResult(),
              IsError(ERR_DNS_NO_MATCHING_SUPPORTED_ALPN));
}

// Verifies that SVCB records are considered optional when ECH is globally
// disabled.
TEST_P(QuicSessionPoolAsyncDnsJobTest, SvcbOptionalWhenEchDisabled) {
  quic_params_->supported_versions = {version_};
  HostResolverEndpointResult endpoint;
  endpoint.ip_endpoints = {IPEndPoint(IPAddress(192, 0, 2, 1), 443)};
  endpoint.metadata.ech_config_list = {1, 2, 3, 4};

  host_resolver_->rules()->AddRule(
      kDefaultServerHostName,
      MockHostResolverBase::RuleResolver::RuleResult(
          {endpoint},
          /*aliases=*/base::flat_set<std::string>{kDefaultServerHostName}));

  ssl_config_service_.SetEchModeGetter(
      std::make_unique<TestStaticEchModeGetter>(EchMode::kDisabled,
                                                kDefaultServerHostName));

  Initialize();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  builder.quic_version = version_;

  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  QuicChromiumClientSession* session = GetActiveSession(kDefaultDestination);
  ASSERT_TRUE(session);
  IPEndPoint peer_address;
  EXPECT_THAT(session->GetDefaultSocket()->GetPeerAddress(&peer_address),
              IsOk());
  EXPECT_EQ(peer_address, IPEndPoint(IPAddress(192, 0, 2, 1), 443));

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// Verifies that updating a job's priority to its current priority does not
// call the host resolver's ChangeRequestPriority.
TEST_P(QuicSessionPoolAsyncDnsJobTest, UpdatePriorityToSamePriority) {
  host_resolver_->set_ondemand_mode(true);
  Initialize();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  builder.priority = DEFAULT_PRIORITY;
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  const size_t resolver_request_id = host_resolver_->last_id();
  EXPECT_EQ(DEFAULT_PRIORITY,
            host_resolver_->request_priority(resolver_request_id));
  EXPECT_EQ(0u, host_resolver_->num_change_request_priority_calls(
                    resolver_request_id));

  // Setting the priority to the same priority should not call
  // ChangeRequestPriority().
  builder.request.SetPriority(DEFAULT_PRIORITY);
  EXPECT_EQ(DEFAULT_PRIORITY,
            host_resolver_->request_priority(resolver_request_id));
  EXPECT_EQ(0u, host_resolver_->num_change_request_priority_calls(
                    resolver_request_id));

  // Changing priority to a new value should call ChangeRequestPriority().
  builder.request.SetPriority(HIGHEST);
  EXPECT_EQ(HIGHEST, host_resolver_->request_priority(resolver_request_id));
  EXPECT_EQ(1u, host_resolver_->num_change_request_priority_calls(
                    resolver_request_id));

  // Setting the priority again to HIGHEST should not call
  // ChangeRequestPriority().
  builder.request.SetPriority(HIGHEST);
  EXPECT_EQ(HIGHEST, host_resolver_->request_priority(resolver_request_id));
  EXPECT_EQ(1u, host_resolver_->num_change_request_priority_calls(
                    resolver_request_id));

  host_resolver_->ResolveAllPending();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// Verifies that ProcessServiceEndpointResults() returns ERR_IO_PENDING when
// service endpoints become empty while an attempt is in flight.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       EndpointsBecomeEmptyWhileAttemptInFlight) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  endpoint_request->set_endpoints({});
  endpoint_request->CallOnServiceEndpointsUpdated();

  EXPECT_FALSE(callback_.have_result());

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);
  EXPECT_FALSE(callback_.have_result());

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// Verifies that AddRequest() subscribes to session creation notifications when
// the secondary connector is awaiting session creation.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       AddRequestWhileSecondaryConnectorAwaitingSessionCreation) {
  if (!async_quic_session()) {
    // Requests wait for the session creation signal only when session
    // creation is asynchronous.
    GTEST_SKIP();
  }

  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockConnectCompleter ipv4_connect_completer;
  MockQuicData ipv4_data(version_);
  ipv4_data.AddConnect(&ipv4_connect_completer);
  ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder1(this);
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback1;
  EXPECT_TRUE(builder1.request.WaitForQuicSessionCreation(
      creation_callback1.callback()));

  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  EXPECT_FALSE(creation_callback1.have_result());

  // The slow timer swaps the IPv4 connector into `secondary_connector_` and
  // creates a new `primary_connector_` looking for IPv6 (which has no
  // candidates).
  FastForwardBy(SlowTimerDelay());
  EXPECT_EQ(crypto_client_stream_factory_.streams().size(), 0u);

  // The secondary connector is awaiting session creation on ipv4_data.
  RequestBuilder builder2(this);
  TestCompletionCallback callback2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback2;
  EXPECT_TRUE(builder2.request.WaitForQuicSessionCreation(
      creation_callback2.callback()));

  ipv4_connect_completer.Complete(OK);
  EXPECT_THAT(creation_callback1.WaitForResult(), IsError(ERR_IO_PENDING));
  EXPECT_THAT(creation_callback2.WaitForResult(), IsError(ERR_IO_PENDING));
  EXPECT_EQ(crypto_client_stream_factory_.streams().size(), 1u);

  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(crypto_client_stream_factory_.streams().size(), 1u);
  EXPECT_TRUE(callback2.have_result());
  EXPECT_THAT(callback2.WaitForResult(), IsOk());

  std::unique_ptr<HttpStream> stream1 = CreateStream(&builder1.request);
  EXPECT_TRUE(stream1.get());
  std::unique_ptr<HttpStream> stream2 = CreateStream(&builder2.request);
  EXPECT_TRUE(stream2.get());

  ipv4_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllWriteDataConsumed();
}

// Verifies that connection failures on the default network before handshake are
// forwarded to requests.
TEST_P(QuicSessionPoolAsyncDnsJobTest, OnConnectionFailedOnDefaultNetwork) {
  if (async_quic_session()) {
    GTEST_SKIP();
  }
  quic_params_->retry_on_alternate_network_before_handshake = true;
  quic_params_->migrate_sessions_on_network_change_v2 = true;
  quic_params_->migrate_sessions_early_v2 = true;
  scoped_mock_network_change_notifier_ =
      std::make_unique<ScopedMockNetworkChangeNotifier>();
  MockNetworkChangeNotifier* mock_ncn =
      scoped_mock_network_change_notifier_->mock_network_change_notifier();
  mock_ncn->ForceNetworkHandlesSupported();
  mock_ncn->SetConnectedNetworksList(
      {kDefaultNetworkForTests, kNewNetworkForTests});

  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();

  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::COLD_START_WITH_CHLO_SENT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddWrite(SYNCHRONOUS, ERR_CONNECTION_RESET);
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data2(version_);
  socket_data2.AddReadPauseForever();
  socket_data2.AddWrite(SYNCHRONOUS, ERR_CONNECTION_RESET);
  socket_data2.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request->add_endpoint(MakeUsableEndpoint("192.168.0.1"));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  EXPECT_TRUE(failed_on_default_network_);

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);
  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_QUIC_HANDSHAKE_FAILED));

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
  socket_data2.ExpectAllReadDataConsumed();
  socket_data2.ExpectAllWriteDataConsumed();
}

class QuicSessionPoolAsyncDnsJobRTTBasedTest
    : public QuicSessionPoolAsyncDnsJobTest {
 public:
  static std::vector<base::test::FeatureRef> Disabled() {
    auto disabled = DisabledFeatures();
    disabled.push_back(features::kAdjustQuicSlowTimerDelay);
    return disabled;
  }

  QuicSessionPoolAsyncDnsJobRTTBasedTest()
      : QuicSessionPoolAsyncDnsJobTest(EnabledFeatures(),
                                       Disabled(),
                                       {{features::kQuicSlowTimerBasedOnRTT,
                                         {{"QuicSlowTimerRTTMultiplier", "2.0"},
                                          {"QuicSlowTimerMin", "10ms"},
                                          {"QuicSlowTimerMax", "1s"}}},
                                        {features::kAsyncDnsQuicJob, {}}}) {}

  static constexpr base::TimeDelta kRTT = base::Milliseconds(50);

  void SetUp() override {
    QuicSessionPoolAsyncDnsJobTest::SetUp();

    // Set up HttpServerProperties with a specific RTT.
    url::SchemeHostPort server(url::kHttpsScheme, kDefaultServerHostName, 443);
    ServerNetworkStats stats;
    stats.srtt = kRTT;
    http_server_properties_->SetServerNetworkStats(
        server, NetworkAnonymizationKey(), stats);
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         QuicSessionPoolAsyncDnsJobRTTBasedTest,
                         ::testing::Bool(),
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return info.param ? "AsyncQuicSession"
                                             : "SyncQuicSession";
                         });

TEST_P(QuicSessionPoolAsyncDnsJobRTTBasedTest, UsesRTTForSlowTimer) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // The IPv6 attempt never finishes its handshake.
  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPauseForever();
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  const double kRTTMultiplier = 2.0;
  const base::TimeDelta kExpectedDelay =
      QuicSessionPoolAsyncDnsJobRTTBasedTest::kRTT * kRTTMultiplier;

  // Wait for just before the timer fires.
  FastForwardBy(kExpectedDelay - base::Milliseconds(1));
  EXPECT_FALSE(callback_.have_result());
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 1u);

  // Timer fires and secondary connector starts IPv4 attempt.
  FastForwardBy(base::Milliseconds(1));
  EXPECT_FALSE(callback_.have_result());
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 2u);

  crypto_client_stream_factory_.streams()[1]->NotifySessionZeroRttComplete();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  ipv6_data.ExpectAllReadDataConsumed();
  ipv6_data.ExpectAllWriteDataConsumed();

  ipv4_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobRTTBasedTest, UsesNqeRTTForSlowTimer) {
  // Clear the ServerNetworkStats RTT set in SetUp().
  url::SchemeHostPort server(url::kHttpsScheme, kDefaultServerHostName, 443);
  http_server_properties_->ClearServerNetworkStats(server,
                                                   NetworkAnonymizationKey());

  // Set up NQE with a specific RTT.
  test_network_quality_estimator_ =
      std::make_unique<TestNetworkQualityEstimator>();
  const base::TimeDelta kNqeRTT = base::Milliseconds(100);
  test_network_quality_estimator_->SetStartTimeNullTransportRtt(kNqeRTT);

  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // The IPv6 attempt never finishes its handshake.
  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPauseForever();
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  const double kRTTMultiplier = 2.0;
  const base::TimeDelta kExpectedDelay = kNqeRTT * kRTTMultiplier;

  // Wait for just before the timer fires.
  FastForwardBy(kExpectedDelay - base::Milliseconds(1));
  EXPECT_FALSE(callback_.have_result());
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 1u);

  // Timer fires and secondary connector starts IPv4 attempt.
  FastForwardBy(base::Milliseconds(1));
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 2u);

  crypto_client_stream_factory_.streams()[1]->NotifySessionZeroRttComplete();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  ipv6_data.ExpectAllReadDataConsumed();
  ipv6_data.ExpectAllWriteDataConsumed();

  ipv4_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllWriteDataConsumed();
}

class QuicSessionPoolAsyncDnsJobStaticTimerTest
    : public QuicSessionPoolAsyncDnsJobTest {
 public:
  static constexpr base::TimeDelta kStaticDelay = base::Milliseconds(250);

  static std::vector<base::test::FeatureRef> Disabled() {
    auto disabled = DisabledFeatures();
    disabled.push_back(features::kQuicSlowTimerBasedOnRTT);
    return disabled;
  }

  QuicSessionPoolAsyncDnsJobStaticTimerTest()
      : QuicSessionPoolAsyncDnsJobTest(EnabledFeatures(),
                                       Disabled(),
                                       {{features::kAdjustQuicSlowTimerDelay,
                                         {{"QuicSlowTimerDelay", "250ms"}}},
                                        {features::kAsyncDnsQuicJob, {}}}) {}
};

INSTANTIATE_TEST_SUITE_P(All,
                         QuicSessionPoolAsyncDnsJobStaticTimerTest,
                         ::testing::Bool(),
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return info.param ? "AsyncQuicSession"
                                             : "SyncQuicSession";
                         });

TEST_P(QuicSessionPoolAsyncDnsJobStaticTimerTest, UsesStaticTimer) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // The IPv6 attempt never finishes its handshake.
  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPauseForever();
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  // Wait for just before the timer fires.
  FastForwardBy(QuicSessionPoolAsyncDnsJobStaticTimerTest::kStaticDelay -
                base::Milliseconds(1));
  EXPECT_FALSE(callback_.have_result());
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 1u);

  // Timer fires and secondary connector starts IPv4 attempt.
  FastForwardBy(base::Milliseconds(1));
  EXPECT_FALSE(callback_.have_result());
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 2u);

  crypto_client_stream_factory_.streams()[1]->NotifySessionZeroRttComplete();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  ipv4_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllWriteDataConsumed();
}

// Verifies that destroying the pool while an attempt is in flight with
// multiple endpoints does not advance to next candidates and safely cleans up.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       DestroyPoolWhileAttemptInFlightWithMultipleEndpoints) {
  host_resolver_->set_synchronous_mode(true);
  host_resolver_->rules()->AddIPLiteralRule(kDefaultServerHostName,
                                            "192.168.0.1,192.168.0.2", "");
  Initialize();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data1(version_);
  socket_data1.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_INITIAL);
  socket_data1.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(1)
          .AddConnectionCloseFrame(quic::QUIC_CONNECTION_CANCELLED, "net error")
          .AddPaddingFrame()
          .Build());
  socket_data1.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data2(version_);
  socket_data2.AddReadPauseForever();
  socket_data2.AddSocketDataToFactory(socket_factory_.get());

  {
    RequestBuilder builder(this);
    EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));
  }

  pool_.reset();
}

class QuicSessionPoolAsyncDnsJobOptimisticDnsTest
    : public QuicSessionPoolAsyncDnsJobTest {
 protected:
  QuicSessionPoolAsyncDnsJobOptimisticDnsTest()
      : QuicSessionPoolAsyncDnsJobTest(
            EnabledFeatures({features::kOptimisticDnsForQuic}),
            DisabledFeatures(),
            {{features::kAsyncDnsQuicJob, {}}}) {}
};

INSTANTIATE_TEST_SUITE_P(All,
                         QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
                         ::testing::Bool(),
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return info.param ? "AsyncQuicSession"
                                             : "SyncQuicSession";
                         });

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest, StaleFailsFreshSucceeds) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Stale connection attempt will fail at the network level.
  MockQuicData stale_data(version_);
  stale_data.AddConnect(SYNCHRONOUS, ERR_ADDRESS_UNREACHABLE);
  stale_data.AddSocketDataToFactory(socket_factory_.get());

  // Fresh connection attempt will succeed.
  MockQuicData fresh_data(version_);
  fresh_data.AddConnect(SYNCHRONOUS, OK);
  fresh_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  fresh_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  fresh_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  // Resolver provides stale result.
  endpoint_request->set_is_stale_while_refreshing(true);
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  // The job should NOT fail yet, because fresh DNS hasn't arrived.
  EXPECT_FALSE(callback_.have_result());
  // The stale attempt fails on connect because of ERR_ADDRESS_UNREACHABLE.
  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(),
                IsError(ERR_ADDRESS_UNREACHABLE));
  }
  endpoint_request->set_is_stale_while_refreshing(false);
  endpoint_request->set_endpoints({MakeUsableEndpoint(kIpv4Addr2)});

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  if (async_quic_session()) {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // The fresh attempt starts.
  QuicChromiumClientSession* fresh_session =
      GetPendingSession(kDefaultDestination);
  EXPECT_EQ(ToIPEndPoint(fresh_session->peer_address()),
            MakeIPEndPoint(kIpv4Addr2));

  // The fresh attempt succeeds.
  crypto_client_stream_factory_.streams()[0]->NotifySessionZeroRttComplete();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr2));

  stale_data.ExpectAllReadDataConsumed();
  stale_data.ExpectAllWriteDataConsumed();
  fresh_data.ExpectAllReadDataConsumed();
  fresh_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest, StaleSucceeds) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::CONFIRM_HANDSHAKE);

  // Stale connection attempt will succeed.
  MockQuicData stale_data(version_);
  stale_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  stale_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  stale_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  // Resolver provides stale result.
  TestCompletionCallback stale_creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        stale_creation_callback.callback()));
  }

  endpoint_request->set_is_stale_while_refreshing(true);
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(stale_creation_callback.WaitForResult(), IsOk());
  }

  // The job should succeed immediately, without waiting for fresh DNS!
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr1));

  stale_data.ExpectAllReadDataConsumed();
  stale_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
       StaleWinsDualRaceOverFresh) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Stale connection attempt will succeed, but hang initially.
  MockQuicData stale_data(version_);
  stale_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  stale_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  stale_data.AddSocketDataToFactory(socket_factory_.get());
  client_maker_.Reset();

  // Fresh connection attempt will hang in handshake.
  MockQuicData fresh_data(version_);
  fresh_data.AddConnect(SYNCHRONOUS, OK);
  fresh_data.AddReadPauseForever();
  // Fresh attempt is cancelled before it writes its settings packet.
  fresh_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request->set_is_stale_while_refreshing(true);
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    TestCompletionCallback stale_creation_callback;
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        stale_creation_callback.callback()));
    EXPECT_THAT(stale_creation_callback.WaitForResult(),
                IsError(ERR_IO_PENDING));
  }

  EXPECT_FALSE(callback_.have_result());

  // Fresh results arrive containing a different IP.
  endpoint_request->set_is_stale_while_refreshing(false);
  endpoint_request->set_endpoints({MakeUsableEndpoint(kIpv4Addr2)});
  endpoint_request->CallOnServiceEndpointsUpdated();

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  if (async_quic_session()) {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // The stale attempt succeeds first, beating the fresh attempt.
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 2u);
  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr1));

  stale_data.ExpectAllReadDataConsumed();
  stale_data.ExpectAllWriteDataConsumed();
  fresh_data.ExpectAllReadDataConsumed();
  fresh_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
       FreshArrivesDuringStaleHandshake) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Stale connection attempt will hang in handshake and be cancelled before
  // it writes its settings packet.
  MockQuicData stale_data(version_);
  stale_data.AddReadPauseForever();
  stale_data.AddSocketDataToFactory(socket_factory_.get());

  client_maker_.Reset();

  // Fresh connection attempt will succeed.
  MockQuicData fresh_data(version_);
  fresh_data.AddConnect(SYNCHRONOUS, OK);
  fresh_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  fresh_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  fresh_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  // Resolver provides stale result.
  TestCompletionCallback stale_creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        stale_creation_callback.callback()));
  }

  endpoint_request->set_is_stale_while_refreshing(true);
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(stale_creation_callback.WaitForResult(),
                IsError(ERR_IO_PENDING));
  }

  // Stale attempt is active but pending crypto completion.
  EXPECT_FALSE(callback_.have_result());

  // Fresh results arrive containing a different IP.
  endpoint_request->set_is_stale_while_refreshing(false);
  endpoint_request->set_endpoints({MakeUsableEndpoint(kIpv4Addr2)});
  endpoint_request->CallOnServiceEndpointsUpdated();

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  if (async_quic_session()) {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // The fresh attempt succeeds first.
  crypto_client_stream_factory_.streams()[1]->NotifySessionZeroRttComplete();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr2));

  stale_data.ExpectAllReadDataConsumed();
  stale_data.ExpectAllWriteDataConsumed();
  fresh_data.ExpectAllReadDataConsumed();
  fresh_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
       FreshDnsReturnsSameAsStale) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Stale connection attempt will hang in handshake.
  MockQuicData stale_data(version_);
  stale_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  stale_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  stale_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback stale_creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        stale_creation_callback.callback()));
  }

  endpoint_request->set_is_stale_while_refreshing(true);
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(stale_creation_callback.WaitForResult(),
                IsError(ERR_IO_PENDING));
  }

  // Fresh results arrive containing the SAME IP.
  endpoint_request->set_is_stale_while_refreshing(false);
  endpoint_request->set_endpoints({MakeUsableEndpoint(kIpv4Addr1)});
  endpoint_request->CallOnServiceEndpointsUpdated();

  // Notice NO new session creation is expected!
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  // Only the stale stream exists. Completing it completes the job.
  crypto_client_stream_factory_.streams()[0]->NotifySessionZeroRttComplete();
  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr1));

  stale_data.ExpectAllReadDataConsumed();
  stale_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
       StaleSlowTimerDualFamilyHappyEyeballs) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Stale IPv6 attempt hangs in handshake.
  MockQuicData ipv6_data(version_);
  ipv6_data.AddReadPauseForever();
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  // Stale IPv4 attempt started after slow timer succeeds.
  client_maker_.Reset();
  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request->set_is_stale_while_refreshing(true);
  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    TestCompletionCallback stale_creation_callback;
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        stale_creation_callback.callback()));
    EXPECT_THAT(stale_creation_callback.WaitForResult(),
                IsError(ERR_IO_PENDING));
  }

  // Primary connector starts IPv6 attempt.
  QuicChromiumClientSession* ipv6_session =
      GetPendingSession(kDefaultDestination);
  EXPECT_EQ(ToIPEndPoint(ipv6_session->peer_address()),
            MakeIPEndPoint(kIpv6Addr1));
  // Slow timer fires, spawning secondary connector on stale IPv4 in parallel.
  FastForwardBy(SlowTimerDelay());

  if (async_quic_session()) {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 2u);

  endpoint_request->set_is_stale_while_refreshing(false);
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  crypto_client_stream_factory_.streams()[1]->NotifySessionZeroRttComplete();
  crypto_client_stream_factory_.streams()[1]->NotifySessionOneRttKeyAvailable();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr1));
  EXPECT_FALSE(QuicSessionPoolPeer::IsLiveSession(pool_.get(), ipv6_session));

  ipv4_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllWriteDataConsumed();
  ipv6_data.ExpectAllReadDataConsumed();
  ipv6_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest, StaleFailsFreshFails) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();

  // Stale attempt fails.
  MockQuicData stale_data(version_);
  stale_data.AddConnect(SYNCHRONOUS, ERR_ADDRESS_UNREACHABLE);
  stale_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request->set_is_stale_while_refreshing(true);
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  EXPECT_FALSE(callback_.have_result());

  // Fresh DNS fails.
  endpoint_request->set_is_stale_while_refreshing(false);
  endpoint_request->set_endpoints({});
  endpoint_request->CallOnServiceEndpointRequestFinished(ERR_NAME_NOT_RESOLVED);

  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_NAME_NOT_RESOLVED));

  stale_data.ExpectAllReadDataConsumed();
  stale_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
       StaleFailsFreshSucceedsOnSameIP) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Stale connection attempt will fail synchronously.
  MockQuicData stale_data(version_);
  stale_data.AddConnect(SYNCHRONOUS, ERR_CONNECTION_REFUSED);
  stale_data.AddSocketDataToFactory(socket_factory_.get());

  client_maker_.Reset();

  // Fresh connection attempt will succeed on the exact same IP.
  MockQuicData fresh_data(version_);
  fresh_data.AddConnect(SYNCHRONOUS, OK);
  fresh_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  fresh_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  fresh_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->set_is_stale_while_refreshing(true);
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(),
                IsError(ERR_CONNECTION_REFUSED));
  }

  // The stale attempt has now failed. The job stays alive waiting for fresh
  // DNS. We complete fresh DNS, returning the exact same IP.
  endpoint_request->set_is_stale_while_refreshing(false);

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);
  if (async_quic_session()) {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // The fresh attempt should now be active in handshake.
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 1u);
  crypto_client_stream_factory_.streams()[0]->NotifySessionZeroRttComplete();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  stale_data.ExpectAllReadDataConsumed();
  stale_data.ExpectAllWriteDataConsumed();
  fresh_data.ExpectAllReadDataConsumed();
  fresh_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
       FreshDnsFailsWhileStaleHangs) {
  base::HistogramTester histograms;
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Stale connection attempt will hang in handshake.
  MockQuicData stale_data(version_);
  stale_data.AddConnect(SYNCHRONOUS, OK);
  stale_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  stale_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback stale_creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        stale_creation_callback.callback()));
  }

  endpoint_request->set_is_stale_while_refreshing(true);
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(stale_creation_callback.WaitForResult(),
                IsError(ERR_IO_PENDING));
  }

  // A hard DNS error on fresh DNS should immediately fail the job,
  // aborting the hanging stale attempt.
  endpoint_request->set_is_stale_while_refreshing(false);
  endpoint_request->CallOnServiceEndpointRequestFinished(ERR_NAME_NOT_RESOLVED);

  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_NAME_NOT_RESOLVED));

  stale_data.ExpectAllReadDataConsumed();
  stale_data.ExpectAllWriteDataConsumed();
  histograms.ExpectUniqueTimeSample(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Canceled.First.IPv4",
      base::TimeDelta(), 1);
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
       StaleFailsSessionCreationThenFreshPools) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  endpoint_request1->add_endpoint(MakeUsableEndpoint(kIpv4Addr2));
  endpoint_request1->CompleteStartAsynchronously(OK);

  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  // Setup an existing session on IP B.
  MockQuicData existing_data(version_);
  existing_data.AddConnect(SYNCHRONOUS, OK);
  existing_data.AddReadPauseForever();
  existing_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  existing_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder1(this);
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  client_maker_.Reset();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

  // Stale connection attempt will fail synchronously (IP A).
  MockQuicData stale_data(version_);
  stale_data.AddConnect(SYNCHRONOUS, ERR_CONNECTION_REFUSED);
  stale_data.AddSocketDataToFactory(socket_factory_.get());

  // Add the second request which will do the dual race.
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();

  TestCompletionCallback callback2;
  RequestBuilder builder2(this);
  builder2.url = GURL("https://mail.example.org/");
  builder2.destination = url::SchemeHostPort(
      url::kHttpsScheme, kServer2HostName, kDefaultServerPort);
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request2->set_is_stale_while_refreshing(true);
  endpoint_request2->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointsUpdated();

  // The stale attempt has now failed. The job stays alive waiting for fresh
  // DNS. We complete fresh DNS, returning IP B, which matches the existing
  // session.
  endpoint_request2->set_is_stale_while_refreshing(false);
  endpoint_request2->add_endpoint(MakeUsableEndpoint(kIpv4Addr2));
  endpoint_request2->CallOnServiceEndpointRequestFinished(OK);

  EXPECT_THAT(callback2.WaitForResult(), IsOk());

  stale_data.ExpectAllReadDataConsumed();
  stale_data.ExpectAllWriteDataConsumed();
  existing_data.ExpectAllReadDataConsumed();
  existing_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
       EagerPoolingWhileAttemptsInFlight) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  endpoint_request1->add_endpoint(MakeUsableEndpoint(kIpv4Addr2));
  endpoint_request1->CompleteStartAsynchronously(OK);
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  // Setup an existing session on IP B.
  MockQuicData existing_data(version_);
  existing_data.AddConnect(SYNCHRONOUS, OK);
  existing_data.AddReadPauseForever();
  existing_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  existing_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder1(this);
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  client_maker_.Reset();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Second request will get IP A, which hangs.
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();

  MockQuicData hanging_data(version_);
  hanging_data.AddConnect(SYNCHRONOUS, OK);
  hanging_data.AddReadPauseForever();
  hanging_data.AddSocketDataToFactory(socket_factory_.get());

  TestCompletionCallback callback2;
  RequestBuilder builder2(this);
  builder2.url = GURL("https://mail.example.org/");
  builder2.destination =
      url::SchemeHostPort(url::kHttpsScheme, "mail.example.org", 443);
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request2->set_endpoints({MakeUsableV6Endpoint(kIpv6Addr1)});
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  EXPECT_FALSE(callback2.have_result());

  // Now, incrementally add IP B (which has the active session).
  // The job should eagerly pool to the existing session and complete,
  // without waiting for IP A to fail or finish.
  endpoint_request2->set_endpoints(
      {MakeUsableDualEndpoint(kIpv6Addr1, kIpv4Addr2)});
  endpoint_request2->CallOnServiceEndpointsUpdated();

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  std::unique_ptr<QuicChromiumClientSession::Handle> handle1 =
      builder1.request.ReleaseSessionHandle();
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      builder2.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle1);
  ASSERT_TRUE(handle2);
  EXPECT_TRUE(handle2->SharesSameSession(*handle1));

  existing_data.ExpectAllReadDataConsumed();
  existing_data.ExpectAllWriteDataConsumed();
  hanging_data.ExpectAllReadDataConsumed();
  hanging_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
       StaleEvaluatedForPoolingThenFreshPoolsOnSecondEndpoint) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  endpoint_request1->add_endpoint(MakeUsableEndpoint(kIpv4Addr2));
  endpoint_request1->CompleteStartAsynchronously(OK);

  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  // Setup an existing session on IP 2 (kIpv4Addr2).
  MockQuicData existing_data(version_);
  existing_data.AddConnect(SYNCHRONOUS, OK);
  existing_data.AddReadPauseForever();
  existing_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  existing_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder1(this);
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  client_maker_.Reset();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Stale attempt will hang on IP 1 (kIpv4Addr1).
  MockQuicData stale_data(version_);
  stale_data.AddConnect(SYNCHRONOUS, OK);
  stale_data.AddReadPauseForever();
  stale_data.AddSocketDataToFactory(socket_factory_.get());

  // Second request for server2.
  net_log_observer_.Clear();
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();

  TestCompletionCallback callback2;
  RequestBuilder builder2(this);
  builder2.url = GURL("https://mail.example.org/");
  builder2.destination = url::SchemeHostPort(
      url::kHttpsScheme, kServer2HostName, kDefaultServerPort);
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  // Stale resolution delivers 2 endpoints: IP 1 and IP 3 (neither is IP 2).
  endpoint_request2->set_is_stale_while_refreshing(true);
  endpoint_request2->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request2->add_endpoint(MakeUsableEndpoint("192.168.0.3"));
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // Fresh DNS arrives delivering 2 endpoints: IP 1 and IP 2 (IP 2 matches
  // existing session). IP 2 at index 1 is evaluated and pooled to.
  endpoint_request2->set_is_stale_while_refreshing(false);
  endpoint_request2->set_endpoints(
      {MakeUsableEndpoint(kIpv4Addr1), MakeUsableEndpoint(kIpv4Addr2)});
  endpoint_request2->CallOnServiceEndpointRequestFinished(OK);

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  std::unique_ptr<QuicChromiumClientSession::Handle> handle1 =
      builder1.request.ReleaseSessionHandle();
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      builder2.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle1);
  ASSERT_TRUE(handle2);
  EXPECT_TRUE(handle2->SharesSameSession(*handle1));

  // The slow timer should be armed only once (for the stale attempt) and not
  // a second time when fresh DNS immediately pools to the existing session.
  EXPECT_EQ(
      net_log_observer_
          .GetEntriesWithType(
              NetLogEventType::QUIC_SESSION_POOL_ASYNC_DNS_JOB_SLOW_TIMER_ARMED)
          .size(),
      1u);

  existing_data.ExpectAllReadDataConsumed();
  existing_data.ExpectAllWriteDataConsumed();
  stale_data.ExpectAllReadDataConsumed();
  stale_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
       PromotedStaleAttemptFiresSlowTimerWithDeductedElapsed) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Stale IPv4 attempt will hang in handshake and be cancelled before writing
  // its settings packet.
  MockQuicData ipv4_data(version_);
  ipv4_data.AddConnect(SYNCHRONOUS, OK);
  ipv4_data.AddReadPauseForever();
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  // Fresh IPv6 attempt will succeed.
  client_maker_.Reset();
  MockQuicData ipv6_data(version_);
  ipv6_data.AddConnect(SYNCHRONOUS, OK);
  ipv6_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  ipv6_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request->set_is_stale_while_refreshing(true);
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    TestCompletionCallback stale_creation_callback;
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        stale_creation_callback.callback()));
    EXPECT_THAT(stale_creation_callback.WaitForResult(),
                IsError(ERR_IO_PENDING));
  }

  // Half of the slow timer delay elapses while the stale IPv4 attempt runs.
  FastForwardBy(SlowTimerDelay() / 2);

  // Fresh results arrive with IPv6 and IPv4.
  // The stale IPv4 attempt is promoted to fresh_state_.primary_connector.
  // Its slow timer is armed with the remaining half of SlowTimerDelay().
  endpoint_request->set_is_stale_while_refreshing(false);
  endpoint_request->set_endpoints(
      {MakeUsableV6Endpoint(kIpv6Addr1), MakeUsableEndpoint(kIpv4Addr1)});
  endpoint_request->CallOnServiceEndpointsUpdated();

  // Advancing by only a quarter does not fire the slow timer yet.
  FastForwardBy(SlowTimerDelay() / 4);
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 1u);

  // Advancing the remaining quarter fires the slow timer.
  FastForwardBy(SlowTimerDelay() / 4);

  if (async_quic_session()) {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // A second stream (IPv6 on secondary connector) should now be active.
  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 2u);

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  // The fresh IPv6 attempt succeeds, winning the race.
  crypto_client_stream_factory_.streams()[1]->NotifySessionZeroRttComplete();
  crypto_client_stream_factory_.streams()[1]->NotifySessionOneRttKeyAvailable();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv6Addr1));

  ipv4_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllWriteDataConsumed();
  ipv6_data.ExpectAllReadDataConsumed();
  ipv6_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
       PromoteStaleConnectors_IPv6SecondarySwappedToPrimary) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Stale attempt (IPv6) will succeed.
  MockQuicData stale_ipv6_data(version_);
  stale_ipv6_data.AddConnect(SYNCHRONOUS, OK);
  stale_ipv6_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  stale_ipv6_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  stale_ipv6_data.AddSocketDataToFactory(socket_factory_.get());
  client_maker_.Reset();

  // Fresh attempt (IPv4) will hang in handshake and get cancelled.
  MockQuicData fresh_ipv4_data(version_);
  fresh_ipv4_data.AddConnect(SYNCHRONOUS, OK);
  fresh_ipv4_data.AddReadPauseForever();
  fresh_ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  // 1. Stale DNS returns IPv6 first.
  endpoint_request->set_is_stale_while_refreshing(true);
  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    TestCompletionCallback stale_creation_callback;
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        stale_creation_callback.callback()));
    EXPECT_THAT(stale_creation_callback.WaitForResult(),
                IsError(ERR_IO_PENDING));
  }

  EXPECT_FALSE(callback_.have_result());

  // 2. Fresh DNS arrives initially with only IPv4.
  // The stale IPv6 connector is not in the fresh list, so it is not promoted.
  // Fresh state creates fresh_state_.primary_connector attempting IPv4.
  endpoint_request->set_is_stale_while_refreshing(false);
  endpoint_request->set_endpoints({MakeUsableEndpoint(kIpv4Addr1)});
  endpoint_request->CallOnServiceEndpointsUpdated();

  // 3. A subsequent fresh DNS update now includes the IPv6 endpoint.
  // Since fresh_state_.primary_connector already has an in-flight IPv4 attempt,
  // the stale IPv6 connector is promoted into fresh_state_.secondary_connector.
  // The slot swap detects an IPv4 primary and IPv6 secondary, and swaps them.
  endpoint_request->set_endpoints(
      {MakeUsableEndpoint(kIpv4Addr1), MakeUsableV6Endpoint(kIpv6Addr1)});
  endpoint_request->CallOnServiceEndpointsUpdated();

  EXPECT_FALSE(
      net_log_observer_
          .GetEntriesWithType(
              NetLogEventType::QUIC_SESSION_POOL_ASYNC_DNS_JOB_SLOTS_SWAPPED)
          .empty());

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  if (async_quic_session()) {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // Stream 0 is the stale IPv6 attempt. It succeeds and settles the job.
  ASSERT_GE(crypto_client_stream_factory_.streams().size(), 2u);
  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv6Addr1));

  auto settled_entries = net_log_observer_.GetEntriesWithType(
      NetLogEventType::QUIC_SESSION_POOL_ASYNC_DNS_JOB_CONNECTOR_SETTLED_JOB);
  ASSERT_EQ(settled_entries.size(), 1u);
  EXPECT_TRUE(settled_entries[0].params.FindList("canceled_attempts"));

  stale_ipv6_data.ExpectAllReadDataConsumed();
  stale_ipv6_data.ExpectAllWriteDataConsumed();
  fresh_ipv4_data.ExpectAllReadDataConsumed();
  fresh_ipv4_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
       SlowTimerCancelledWhenSecondaryConnectorPromoted) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Stale attempt (IPv4 address 2) will succeed.
  MockQuicData stale_ipv4_data(version_);
  stale_ipv4_data.AddConnect(SYNCHRONOUS, OK);
  stale_ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  stale_ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  stale_ipv4_data.AddSocketDataToFactory(socket_factory_.get());
  client_maker_.Reset();

  // Fresh attempt (IPv4 address 1) will hang in handshake and get cancelled.
  MockQuicData fresh_ipv4_data(version_);
  fresh_ipv4_data.AddConnect(SYNCHRONOUS, OK);
  fresh_ipv4_data.AddReadPauseForever();
  fresh_ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  // 1. Stale DNS returns IPv4 address 2 first.
  endpoint_request->set_is_stale_while_refreshing(true);
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr2));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    TestCompletionCallback stale_creation_callback;
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        stale_creation_callback.callback()));
    EXPECT_THAT(stale_creation_callback.WaitForResult(),
                IsError(ERR_IO_PENDING));
  }

  EXPECT_FALSE(callback_.have_result());

  // 2. Fresh DNS arrives initially with only IPv4 address 1.
  // The stale connector (kIpv4Addr2) is not in the fresh list, so it is not
  // promoted. Fresh state creates fresh_state_.primary_connector attempting
  // kIpv4Addr1, which arms fresh_state_.slow_timer.
  endpoint_request->set_is_stale_while_refreshing(false);
  endpoint_request->set_endpoints({MakeUsableEndpoint(kIpv4Addr1)});
  endpoint_request->CallOnServiceEndpointsUpdated();

  // 3. A subsequent fresh DNS update adds kIpv4Addr2.
  // Since fresh_state_.primary_connector is busy with kIpv4Addr1, the stale
  // connector is promoted into fresh_state_.secondary_connector.
  // Promotion must stop fresh_state_.slow_timer.
  endpoint_request->set_endpoints(
      {MakeUsableEndpoint(kIpv4Addr1), MakeUsableEndpoint(kIpv4Addr2)});
  endpoint_request->CallOnServiceEndpointsUpdated();

  // 4. Fast-forward past the slow timer duration. If the slow timer was not
  // stopped, OnSlowTimer would fire and crash on
  // CHECK(!state->secondary_connector).
  FastForwardBy(SlowTimerDelay() * 2);

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  if (async_quic_session()) {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // Stale attempt (now in secondary connector) succeeds.
  ASSERT_GE(crypto_client_stream_factory_.streams().size(), 2u);
  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr2));

  stale_ipv4_data.ExpectAllReadDataConsumed();
  stale_ipv4_data.ExpectAllWriteDataConsumed();
  fresh_ipv4_data.ExpectAllReadDataConsumed();
  fresh_ipv4_data.ExpectAllWriteDataConsumed();
}

// When `require_dns_https_alpn` is true, a stale crypto-ready update lacking a
// matching QUIC ALPN must not fail the job early; it must wait for fresh DNS
// results, which may advertise a compatible QUIC ALPN.
TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
       StaleResultWithoutMatchingAlpnWaitsForFreshWhenAlpnRequired) {
  quic_params_->supported_versions = {version_};
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  builder.quic_version = quic::ParsedQuicVersion::Unsupported();
  builder.require_dns_https_alpn = true;
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));

  // Stale cache entry has no QUIC ALPN. The job must not fail early.
  endpoint_request->set_is_stale_while_refreshing(true);
  endpoint_request->add_endpoint(ServiceEndpointBuilder()
                                     .add_v4(kIpv4Addr1, kDefaultServerPort)
                                     .set_alpns({"h2"})
                                     .endpoint());
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  EXPECT_FALSE(host_resolution_callback.have_result());
  EXPECT_TRUE(builder.request.dns_resolution_end_time().is_null());
  EXPECT_FALSE(callback_.have_result());
  ASSERT_TRUE(endpoint_request);

  FastForwardBy(base::Milliseconds(10));

  // Fresh DNS update arrives with a compatible QUIC ALPN.
  endpoint_request->set_is_stale_while_refreshing(false);
  endpoint_request->set_endpoints(
      {ServiceEndpointBuilder()
           .add_v4(kIpv4Addr1, kDefaultServerPort)
           .set_alpns({quic::AlpnForVersion(version_)})
           .endpoint()});
  endpoint_request->CallOnServiceEndpointsUpdated();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_TRUE(host_resolution_callback.have_result());
  EXPECT_EQ(builder.request.dns_resolution_end_time(), base::TimeTicks::Now());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
       StaleAttemptNetworkChangeErrorAbortsJob) {
  base::HistogramTester histograms;
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData stale_ipv6_data(version_);
  stale_ipv6_data.AddConnect(SYNCHRONOUS, ERR_NETWORK_CHANGED);
  stale_ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  HostCache::EntryStaleness staleness;
  staleness.expired_by = base::Seconds(10);
  endpoint_request->set_stale_info(staleness)
      .set_is_stale_while_refreshing(true)
      .add_endpoint(MakeUsableDualEndpoint(kIpv6Addr1, kIpv4Addr1))
      .set_crypto_ready(true)
      .CallOnServiceEndpointsUpdated();

  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_NETWORK_CHANGED));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));

  stale_ipv6_data.ExpectAllReadDataConsumed();
  stale_ipv6_data.ExpectAllWriteDataConsumed();

  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobFailed", 1, 1);
}

class QuicSessionPoolAsyncDnsJobPostHandshakePoolingTest
    : public QuicSessionPoolAsyncDnsJobTest {
 protected:
  QuicSessionPoolAsyncDnsJobPostHandshakePoolingTest()
      : QuicSessionPoolAsyncDnsJobTest(
            EnabledFeatures({features::kPostHandshakeIpPoolingAllEndpoints}),
            DisabledFeatures({features::kProactiveIpPoolingForInFlightJobs}),
            {{features::kAsyncDnsQuicJob, {}}}) {}
};

INSTANTIATE_TEST_SUITE_P(All,
                         QuicSessionPoolAsyncDnsJobPostHandshakePoolingTest,
                         ::testing::Bool(),
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return info.param ? "AsyncQuicSession"
                                             : "SyncQuicSession";
                         });

TEST_P(QuicSessionPoolAsyncDnsJobPostHandshakePoolingTest,
       PostHandshakeIpPoolingAcrossAllResolvedEndpoints) {
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);
  Initialize();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  const GURL kUrl1(kDefaultUrl);
  const GURL kUrl2(kServer2Url);
  const url::SchemeHostPort kOrigin1(kUrl1);
  const url::SchemeHostPort kOrigin2(kUrl2);

  // Simulate two domains returning the same Anycast IPs in different orders:
  // kOrigin1 connects to 192.168.0.1, while kOrigin2 connects to 192.168.0.2
  // (and also has 192.168.0.1 in its resolved list).
  host_resolver_->rules()->AddIPLiteralRuleWithDnsAliases(
      kOrigin1.host(), "192.168.0.1,192.168.0.2",
      std::vector<std::string>{"alias1.example.org"});
  host_resolver_->rules()->AddIPLiteralRuleWithDnsAliases(
      kOrigin2.host(), "192.168.0.2,192.168.0.1",
      std::vector<std::string>{"alias2.example.org"});

  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);
  ProofVerifyDetailsChromium verify_details2 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details2);

  MockQuicData socket_data1(version_);
  socket_data1.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data1.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data1.AddSocketDataToFactory(socket_factory_.get());

  client_maker_.Reset();
  MockQuicData socket_data2(version_);
  socket_data2.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data2.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket(1));
  socket_data2.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(2)
          .AddConnectionCloseFrame(quic::QUIC_CONNECTION_IP_POOLED,
                                   "An active session exists for the given IP.")
          .Build());
  socket_data2.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder1(this);
  builder1.destination = kOrigin1;
  builder1.url = kUrl1;
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback callback2;
  RequestBuilder builder2(this);
  builder2.destination = kOrigin2;
  builder2.url = kUrl2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  crypto_client_stream_factory_.WaitForStreams(2);
  ASSERT_EQ(2u, crypto_client_stream_factory_.streams().size());

  // Complete the first handshake (connected to 192.168.0.1).
  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  // Complete the second handshake (connected to 192.168.0.2). Even though its
  // peer address is 192.168.0.2, it should pool onto the first session via its
  // other resolved Anycast IP (192.168.0.1).
  crypto_client_stream_factory_.streams()[1]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback2.WaitForResult(), IsOk());

  std::unique_ptr<QuicChromiumClientSession::Handle> handle1 =
      builder1.request.ReleaseSessionHandle();
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      builder2.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle1);
  ASSERT_TRUE(handle2);
  EXPECT_TRUE(handle1->SharesSameSession(*handle2));
  EXPECT_THAT(
      handle1->GetDnsAliasesForSessionKey(builder1.request.session_key()),
      testing::ElementsAre("alias1.example.org"));
  EXPECT_THAT(
      handle2->GetDnsAliasesForSessionKey(builder2.request.session_key()),
      testing::ElementsAre("alias2.example.org"));

  socket_data1.ExpectAllReadDataConsumed();
  socket_data1.ExpectAllWriteDataConsumed();
  socket_data2.ExpectAllReadDataConsumed();
  socket_data2.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobPostHandshakePoolingTest,
       PostHandshakeIpPoolingIgnoresNonCryptoReadyEndpoints) {
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  const GURL kUrl1(kDefaultUrl);
  const GURL kUrl2(kServer2Url);
  const url::SchemeHostPort kOrigin1(kUrl1);
  const url::SchemeHostPort kOrigin2(kUrl2);

  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);
  ProofVerifyDetailsChromium verify_details2 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details2);

  MockQuicData socket_data1(version_);
  socket_data1.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data1.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data1.AddSocketDataToFactory(socket_factory_.get());

  // The second connection must NOT send QUIC_CONNECTION_IP_POOLED when
  // `EndpointsCryptoReady()` is false on its resolver request; it should
  // activate its own session on `kIpv4Addr2`.
  client_maker_.Reset();
  MockQuicData socket_data2(version_);
  socket_data2.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data2.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data2.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder1(this);
  builder1.destination = kOrigin1;
  builder1.url = kUrl1;
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback callback2;
  RequestBuilder builder2(this);
  builder2.destination = kOrigin2;
  builder2.url = kUrl2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  // Complete DNS for `kOrigin1` on `kIpv4Addr1` and start an initial attempt
  // for `kOrigin2` on `kIpv4Addr2` while crypto-ready.
  endpoint_request1->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request1->set_crypto_ready(true);
  endpoint_request1->CallOnServiceEndpointRequestFinished(OK);

  endpoint_request2->add_endpoint(MakeUsableEndpoint(kIpv4Addr2));
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointsUpdated();

  crypto_client_stream_factory_.WaitForStreams(2);
  ASSERT_EQ(2u, crypto_client_stream_factory_.streams().size());

  // Activate `kOrigin1`'s session on `kIpv4Addr1`.
  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  // Simulate an intermediate non-crypto-ready DNS update on `endpoint_request2`
  // (e.g. DoH -> insecure DNS fallback delivering `A` records before `HTTPS`),
  // adding `kIpv4Addr1` with `EndpointsCryptoReady() == false`.
  ASSERT_TRUE(endpoint_request2);
  endpoint_request2->set_endpoints(
      {MakeUsableEndpoint(kIpv4Addr2, kIpv4Addr1)});
  endpoint_request2->set_crypto_ready(false);
  endpoint_request2->CallOnServiceEndpointsUpdated();

  // Complete `kOrigin2`'s handshake on `kIpv4Addr2` while `!crypto_ready`.
  // `GetResolvedIpEndpoints()` must ignore the unfinalized `kIpv4Addr1` record
  // and fall back to checking only `peer_address` (`kIpv4Addr2`).
  crypto_client_stream_factory_.streams()[1]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback2.WaitForResult(), IsOk());

  std::unique_ptr<QuicChromiumClientSession::Handle> handle1 =
      builder1.request.ReleaseSessionHandle();
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      builder2.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle1);
  ASSERT_TRUE(handle2);
  EXPECT_FALSE(handle1->SharesSameSession(*handle2));

  socket_data1.ExpectAllReadDataConsumed();
  socket_data1.ExpectAllWriteDataConsumed();
  socket_data2.ExpectAllReadDataConsumed();
  socket_data2.ExpectAllWriteDataConsumed();
}

// Verifies that when the default network disconnects while dual-stack attempts
// are in flight, closing the first unconfirmed session with ERR_NETWORK_CHANGED
// synchronously cancels the other in-flight session (exercising safe session
// iteration in QuicSessionPool::OnNetworkDisconnected) and aborts the job
// without falling back to remaining endpoints.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       OnNetworkDisconnectedAbortsDualStackJobWithoutFallback) {
  quic_params_->migrate_sessions_on_network_change_v2 = true;
  quic_params_->migrate_sessions_early_v2 = true;
  scoped_mock_network_change_notifier_ =
      std::make_unique<ScopedMockNetworkChangeNotifier>();
  MockNetworkChangeNotifier* mock_ncn =
      scoped_mock_network_change_notifier_->mock_network_change_notifier();
  mock_ncn->ForceNetworkHandlesSupported();
  mock_ncn->SetConnectedNetworksList({kDefaultNetworkForTests});

  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  ProofVerifyDetailsChromium verify_details2 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details2);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_socket_data(version_);
  ipv6_socket_data.AddReadPauseForever();
  ipv6_socket_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_socket_data(version_);
  ipv4_socket_data.AddReadPauseForever();
  ipv4_socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request->set_endpoints(
      {MakeUsableDualEndpoint(kIpv6Addr1, kIpv4Addr1),
       MakeUsableEndpoint(kIpv4Addr2)});
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  crypto_client_stream_factory_.WaitForStreams(1);
  FastForwardBy(SlowTimerDelay());
  crypto_client_stream_factory_.WaitForStreams(2);
  ASSERT_EQ(2u, QuicSessionPoolPeer::GetNumLiveSessions(pool_.get()));

  mock_ncn->NotifyNetworkDisconnected(kDefaultNetworkForTests);

  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_NETWORK_CHANGED));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));

  ipv6_socket_data.ExpectAllReadDataConsumed();
  ipv6_socket_data.ExpectAllWriteDataConsumed();
  ipv4_socket_data.ExpectAllReadDataConsumed();
  ipv4_socket_data.ExpectAllWriteDataConsumed();
}

// Verifies that when the default network disconnects, in-flight dual-stack
// jobs abort with ERR_NETWORK_CHANGED (synchronously canceling their sibling
// sessions during QuicSessionPool::OnNetworkDisconnected iteration) rather than
// pooling onto an existing confirmed session via pre-disconnect DNS results.
TEST_P(
    QuicSessionPoolAsyncDnsJobTest,
    OnNetworkDisconnectedAbortsPendingDualStackJobsWithoutPoolingToWaitingSession) {
  quic_params_->migrate_sessions_on_network_change_v2 = true;
  quic_params_->migrate_sessions_early_v2 = true;
  scoped_mock_network_change_notifier_ =
      std::make_unique<ScopedMockNetworkChangeNotifier>();
  MockNetworkChangeNotifier* mock_ncn =
      scoped_mock_network_change_notifier_->mock_network_change_notifier();
  mock_ncn->ForceNetworkHandlesSupported();
  mock_ncn->SetConnectedNetworksList({kDefaultNetworkForTests});

  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request3 =
      fake_resolver_.AddFakeRequest();
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  ProofVerifyDetailsChromium verify_details2 = DefaultProofVerifyDetails();
  ProofVerifyDetailsChromium verify_details3 = DefaultProofVerifyDetails();
  ProofVerifyDetailsChromium verify_details4 = DefaultProofVerifyDetails();
  ProofVerifyDetailsChromium verify_details5 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details2);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details3);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details4);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details5);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data1(version_);
  socket_data1.AddReadPauseForever();
  socket_data1.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data2(version_);
  socket_data2.AddReadPauseForever();
  socket_data2.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data3(version_);
  socket_data3.AddReadPauseForever();
  socket_data3.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data4(version_);
  socket_data4.AddReadPauseForever();
  socket_data4.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData active_socket_data(version_);
  active_socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  active_socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  active_socket_data.AddSocketDataToFactory(socket_factory_.get());

  const url::SchemeHostPort server2(url::kHttpsScheme, kServer2HostName,
                                    kDefaultServerPort);
  RequestBuilder builder2(this);
  builder2.destination = server2;
  builder2.url = GURL(kServer2Url);
  TestCompletionCallback callback2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  const url::SchemeHostPort server3(url::kHttpsScheme, kServer3HostName,
                                    kDefaultServerPort);
  RequestBuilder builder3(this);
  builder3.destination = server3;
  builder3.url = GURL(kServer3Url);
  TestCompletionCallback callback3;
  builder3.callback = callback3.callback();
  EXPECT_THAT(builder3.CallRequest(), IsError(ERR_IO_PENDING));

  RequestBuilder builder1(this);
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request2->set_endpoints(
      {MakeUsableDualEndpoint(kIpv6Addr1, kIpv4Addr1)});
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointRequestFinished(OK);

  endpoint_request3->set_endpoints(
      {MakeUsableDualEndpoint(kIpv6Addr2, kIpv4Addr1)});
  endpoint_request3->set_crypto_ready(true);
  endpoint_request3->CallOnServiceEndpointRequestFinished(OK);

  crypto_client_stream_factory_.WaitForStreams(2);
  FastForwardBy(SlowTimerDelay());
  crypto_client_stream_factory_.WaitForStreams(4);

  endpoint_request1->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request1->set_crypto_ready(true);
  endpoint_request1->CallOnServiceEndpointRequestFinished(OK);
  crypto_client_stream_factory_.WaitForStreams(5);
  ASSERT_EQ(5u, crypto_client_stream_factory_.streams().size());

  crypto_client_stream_factory_.streams()[4]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  QuicChromiumClientSession* active_session =
      GetActiveSession(kDefaultDestination);
  ASSERT_TRUE(active_session);
  ASSERT_TRUE(active_session->OneRttKeysAvailable());
  ASSERT_EQ(5u, QuicSessionPoolPeer::GetNumLiveSessions(pool_.get()));

  mock_ncn->SetConnectedNetworksList({});
  mock_ncn->NotifyNetworkDisconnected(kDefaultNetworkForTests);

  EXPECT_THAT(callback2.WaitForResult(), IsError(ERR_NETWORK_CHANGED));
  EXPECT_THAT(callback3.WaitForResult(), IsError(ERR_NETWORK_CHANGED));
  EXPECT_FALSE(HasActiveSession(server2));
  EXPECT_FALSE(HasActiveSession(server3));
  EXPECT_TRUE(QuicSessionPoolPeer::IsLiveSession(pool_.get(), active_session));

  std::unique_ptr<QuicChromiumClientSession::Handle> handle1 =
      builder1.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle1);
  EXPECT_FALSE(net_log_observer_
                   .GetEntriesWithType(
                       NetLogEventType::
                           QUIC_CONNECTION_MIGRATION_WAITING_FOR_NEW_NETWORK)
                   .empty());

  socket_data1.ExpectAllReadDataConsumed();
  socket_data1.ExpectAllWriteDataConsumed();
  socket_data2.ExpectAllReadDataConsumed();
  socket_data2.ExpectAllWriteDataConsumed();
  socket_data3.ExpectAllReadDataConsumed();
  socket_data3.ExpectAllWriteDataConsumed();
  socket_data4.ExpectAllReadDataConsumed();
  socket_data4.ExpectAllWriteDataConsumed();
  active_socket_data.ExpectAllReadDataConsumed();
  active_socket_data.ExpectAllWriteDataConsumed();
}

// A fresh attempt fails with an ordinary error while DNS is still in flight.
// When the resolver then finishes with ERR_NETWORK_CHANGED, the job fails with
// the resolver's error instead of the earlier attempt failure.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       ResolverNetworkChangeAfterAttemptFailureAbortsJob) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddConnect(SYNCHRONOUS, ERR_CONNECTION_REFUSED);
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  EXPECT_EQ(
      builder.request.WaitForQuicSessionCreation(creation_callback.callback()),
      async_quic_session());

  // Only the AAAA answer has arrived. Its single candidate fails.
  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    EXPECT_THAT(host_resolution_callback.WaitForResult(),
                IsError(ERR_IO_PENDING));
    EXPECT_THAT(creation_callback.WaitForResult(),
                IsError(ERR_CONNECTION_REFUSED));
  } else {
    EXPECT_THAT(host_resolution_callback.WaitForResult(),
                IsError(ERR_CONNECTION_REFUSED));
  }
  // The job keeps waiting for the remaining DNS answers.
  FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(callback_.have_result());

  endpoint_request->CallOnServiceEndpointRequestFinished(ERR_NETWORK_CHANGED);

  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_NETWORK_CHANGED));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));

  std::vector<NetLogEntry> entries = net_log_observer_.GetEntriesWithType(
      NetLogEventType::
          QUIC_SESSION_POOL_ASYNC_DNS_JOB_SERVICE_ENDPOINT_REQUEST_FINISHED);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].params.FindBool("ignored_late_error"), false);

  ipv6_data.ExpectAllReadDataConsumed();
  ipv6_data.ExpectAllWriteDataConsumed();
}

// The resolver finishes with ERR_NETWORK_CHANGED while a fresh attempt is in
// flight. The job cancels the attempt and fails with the resolver's error.
TEST_P(QuicSessionPoolAsyncDnsJobTest,
       ResolverNetworkChangeCancelsInFlightAttemptAndAbortsJob) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // The attempt is canceled before the handshake makes progress, so no write
  // is expected.
  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback host_resolution_callback;
  EXPECT_TRUE(builder.request.WaitForHostResolution(
      host_resolution_callback.callback()));
  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();
  EXPECT_THAT(host_resolution_callback.WaitForResult(),
              IsError(ERR_IO_PENDING));
  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  ASSERT_TRUE(GetPendingSession(kDefaultDestination));

  endpoint_request->CallOnServiceEndpointRequestFinished(ERR_NETWORK_CHANGED);

  EXPECT_THAT(callback_.WaitForResult(), IsError(ERR_NETWORK_CHANGED));
  EXPECT_FALSE(HasActiveSession(kDefaultDestination));

  std::vector<NetLogEntry> entries = net_log_observer_.GetEntriesWithType(
      NetLogEventType::
          QUIC_SESSION_POOL_ASYNC_DNS_JOB_SERVICE_ENDPOINT_REQUEST_FINISHED);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].params.FindBool("ignored_late_error"), false);

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

class QuicSessionPoolAsyncDnsJobNoAbortOnNetworkChangeTest
    : public QuicSessionPoolAsyncDnsJobTest {
 protected:
  QuicSessionPoolAsyncDnsJobNoAbortOnNetworkChangeTest()
      : QuicSessionPoolAsyncDnsJobTest(
            EnabledFeatures(),
            DisabledFeatures(),
            {{features::kAsyncDnsQuicJob,
              {{features::kAsyncDnsQuicJobAbortOnNetworkChange.name,
                "false"}}}}) {}
};

INSTANTIATE_TEST_SUITE_P(All,
                         QuicSessionPoolAsyncDnsJobNoAbortOnNetworkChangeTest,
                         ::testing::Bool(),
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return info.param ? "AsyncQuicSession"
                                             : "SyncQuicSession";
                         });

// When `kAsyncDnsQuicJobAbortOnNetworkChange` is disabled, an attempt failing
// with ERR_NETWORK_CHANGED advances to the remaining candidate.
TEST_P(QuicSessionPoolAsyncDnsJobNoAbortOnNetworkChangeTest,
       NetworkChangeErrorContinuesToNextCandidate) {
  base::HistogramTester histograms;
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  ProofVerifyDetailsChromium verify_details2 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details2);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddConnect(SYNCHRONOUS, ERR_NETWORK_CHANGED);
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_data(version_);
  ipv4_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  ipv4_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request->set_endpoints(
      {MakeUsableDualEndpoint(kIpv6Addr1, kIpv4Addr1)});
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(ToIPEndPoint(GetActiveSession(kDefaultDestination)->peer_address()),
            MakeIPEndPoint(kIpv4Addr1));

  ipv6_data.ExpectAllReadDataConsumed();
  ipv6_data.ExpectAllWriteDataConsumed();
  ipv4_data.ExpectAllReadDataConsumed();
  ipv4_data.ExpectAllWriteDataConsumed();

  histograms.ExpectUniqueSample(
      "Net.QuicSession.AsyncDnsJob.AttemptsPerJob.JobSucceeded", 2, 1);
}

// When `kAsyncDnsQuicJobAbortOnNetworkChange` is disabled, a resolver that
// finishes with ERR_NETWORK_CHANGED after an attempt started does not fail the
// job. The attempt succeeds and the request gets a session.
TEST_P(QuicSessionPoolAsyncDnsJobNoAbortOnNetworkChangeTest,
       ResolverNetworkChangeIgnoredAfterAttemptStarted) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback creation_callback;
  if (async_quic_session()) {
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
  }

  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  endpoint_request->CallOnServiceEndpointRequestFinished(ERR_NETWORK_CHANGED);
  EXPECT_FALSE(callback_.have_result());

  std::vector<NetLogEntry> entries = net_log_observer_.GetEntriesWithType(
      NetLogEventType::
          QUIC_SESSION_POOL_ASYNC_DNS_JOB_SERVICE_ENDPOINT_REQUEST_FINISHED);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].params.FindBool("ignored_late_error"), true);

  if (async_quic_session()) {
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }
  crypto_client_stream_factory_.last_stream()->NotifySessionZeroRttComplete();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream.get());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

// Verifies that when the default network disconnects while dual-stack attempts
// are in flight and `kAsyncDnsQuicJobAbortOnNetworkChange` is disabled, the job
// falls back to a remaining endpoint using 0-RTT.
TEST_P(QuicSessionPoolAsyncDnsJobNoAbortOnNetworkChangeTest,
       OnNetworkDisconnectedFallsBackToZeroRttEndpoint) {
  quic_params_->migrate_sessions_on_network_change_v2 = true;
  quic_params_->migrate_sessions_early_v2 = true;
  scoped_mock_network_change_notifier_ =
      std::make_unique<ScopedMockNetworkChangeNotifier>();
  MockNetworkChangeNotifier* mock_ncn =
      scoped_mock_network_change_notifier_->mock_network_change_notifier();
  mock_ncn->ForceNetworkHandlesSupported();
  mock_ncn->SetConnectedNetworksList({kDefaultNetworkForTests});

  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  ProofVerifyDetailsChromium verify_details2 = DefaultProofVerifyDetails();
  ProofVerifyDetailsChromium verify_details3 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details2);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details3);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_socket_data(version_);
  ipv6_socket_data.AddReadPauseForever();
  ipv6_socket_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData ipv4_socket_data(version_);
  ipv4_socket_data.AddReadPauseForever();
  ipv4_socket_data.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData fallback_socket_data(version_);
  fallback_socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);
  fallback_socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  fallback_socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request->set_endpoints(
      {MakeUsableDualEndpoint(kIpv6Addr1, kIpv4Addr1),
       MakeUsableEndpoint(kIpv4Addr2)});
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  crypto_client_stream_factory_.WaitForStreams(1);
  FastForwardBy(SlowTimerDelay());
  crypto_client_stream_factory_.WaitForStreams(2);
  ASSERT_EQ(2u, QuicSessionPoolPeer::GetNumLiveSessions(pool_.get()));

  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  mock_ncn->NotifyNetworkDisconnected(kDefaultNetworkForTests);

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_TRUE(HasActiveSession(kDefaultDestination));
  std::unique_ptr<HttpStream> stream = CreateStream(&builder.request);
  EXPECT_TRUE(stream);

  ipv6_socket_data.ExpectAllReadDataConsumed();
  ipv6_socket_data.ExpectAllWriteDataConsumed();
  ipv4_socket_data.ExpectAllReadDataConsumed();
  ipv4_socket_data.ExpectAllWriteDataConsumed();
  fallback_socket_data.ExpectAllReadDataConsumed();
  fallback_socket_data.ExpectAllWriteDataConsumed();
}

// Verifies that in-flight dual-stack requests pool onto an existing confirmed
// session waiting for a new network when the default network disconnects and
// `kAsyncDnsQuicJobAbortOnNetworkChange` is disabled.
TEST_P(QuicSessionPoolAsyncDnsJobNoAbortOnNetworkChangeTest,
       OnNetworkDisconnectedPoolsPendingDualStackJobsToWaitingSession) {
  quic_params_->migrate_sessions_on_network_change_v2 = true;
  quic_params_->migrate_sessions_early_v2 = true;
  scoped_mock_network_change_notifier_ =
      std::make_unique<ScopedMockNetworkChangeNotifier>();
  MockNetworkChangeNotifier* mock_ncn =
      scoped_mock_network_change_notifier_->mock_network_change_notifier();
  mock_ncn->ForceNetworkHandlesSupported();
  mock_ncn->SetConnectedNetworksList({kDefaultNetworkForTests});

  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request3 =
      fake_resolver_.AddFakeRequest();
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  ProofVerifyDetailsChromium verify_details2 = DefaultProofVerifyDetails();
  ProofVerifyDetailsChromium verify_details3 = DefaultProofVerifyDetails();
  ProofVerifyDetailsChromium verify_details4 = DefaultProofVerifyDetails();
  ProofVerifyDetailsChromium verify_details5 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details2);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details3);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details4);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details5);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data1(version_);
  socket_data1.AddReadPauseForever();
  socket_data1.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data2(version_);
  socket_data2.AddReadPauseForever();
  socket_data2.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data3(version_);
  socket_data3.AddReadPauseForever();
  socket_data3.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data4(version_);
  socket_data4.AddReadPauseForever();
  socket_data4.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData active_socket_data(version_);
  active_socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  active_socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  active_socket_data.AddSocketDataToFactory(socket_factory_.get());

  const url::SchemeHostPort server2(url::kHttpsScheme, kServer2HostName,
                                    kDefaultServerPort);
  RequestBuilder builder2(this);
  builder2.destination = server2;
  builder2.url = GURL(kServer2Url);
  TestCompletionCallback callback2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  const url::SchemeHostPort server3(url::kHttpsScheme, kServer3HostName,
                                    kDefaultServerPort);
  RequestBuilder builder3(this);
  builder3.destination = server3;
  builder3.url = GURL(kServer3Url);
  TestCompletionCallback callback3;
  builder3.callback = callback3.callback();
  EXPECT_THAT(builder3.CallRequest(), IsError(ERR_IO_PENDING));

  RequestBuilder builder1(this);
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request2->set_endpoints(
      {MakeUsableDualEndpoint(kIpv6Addr1, kIpv4Addr1)});
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointRequestFinished(OK);

  endpoint_request3->set_endpoints(
      {MakeUsableDualEndpoint(kIpv6Addr2, kIpv4Addr1)});
  endpoint_request3->set_crypto_ready(true);
  endpoint_request3->CallOnServiceEndpointRequestFinished(OK);

  crypto_client_stream_factory_.WaitForStreams(2);
  FastForwardBy(SlowTimerDelay());
  crypto_client_stream_factory_.WaitForStreams(4);

  endpoint_request1->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request1->set_crypto_ready(true);
  endpoint_request1->CallOnServiceEndpointRequestFinished(OK);
  crypto_client_stream_factory_.WaitForStreams(5);
  ASSERT_EQ(5u, crypto_client_stream_factory_.streams().size());

  crypto_client_stream_factory_.streams()[4]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  QuicChromiumClientSession* active_session =
      GetActiveSession(kDefaultDestination);
  ASSERT_TRUE(active_session);
  ASSERT_TRUE(active_session->OneRttKeysAvailable());
  ASSERT_EQ(5u, QuicSessionPoolPeer::GetNumLiveSessions(pool_.get()));

  mock_ncn->SetConnectedNetworksList({});
  mock_ncn->NotifyNetworkDisconnected(kDefaultNetworkForTests);

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_THAT(callback3.WaitForResult(), IsOk());
  EXPECT_TRUE(QuicSessionPoolPeer::IsLiveSession(pool_.get(), active_session));

  std::unique_ptr<QuicChromiumClientSession::Handle> handle1 =
      builder1.request.ReleaseSessionHandle();
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      builder2.request.ReleaseSessionHandle();
  std::unique_ptr<QuicChromiumClientSession::Handle> handle3 =
      builder3.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle1);
  ASSERT_TRUE(handle2);
  ASSERT_TRUE(handle3);
  EXPECT_TRUE(handle2->SharesSameSession(*handle1));
  EXPECT_TRUE(handle3->SharesSameSession(*handle1));
  EXPECT_FALSE(net_log_observer_
                   .GetEntriesWithType(
                       NetLogEventType::
                           QUIC_CONNECTION_MIGRATION_WAITING_FOR_NEW_NETWORK)
                   .empty());

  socket_data1.ExpectAllReadDataConsumed();
  socket_data1.ExpectAllWriteDataConsumed();
  socket_data2.ExpectAllReadDataConsumed();
  socket_data2.ExpectAllWriteDataConsumed();
  socket_data3.ExpectAllReadDataConsumed();
  socket_data3.ExpectAllWriteDataConsumed();
  socket_data4.ExpectAllReadDataConsumed();
  socket_data4.ExpectAllWriteDataConsumed();
  active_socket_data.ExpectAllReadDataConsumed();
  active_socket_data.ExpectAllWriteDataConsumed();
}

class QuicSessionPoolAsyncDnsJobProactivePoolingTest
    : public QuicSessionPoolAsyncDnsJobTest {
 protected:
  QuicSessionPoolAsyncDnsJobProactivePoolingTest()
      : QuicSessionPoolAsyncDnsJobTest(
            EnabledFeatures({features::kProactiveIpPoolingForInFlightJobs}),
            DisabledFeatures(),
            {{features::kAsyncDnsQuicJob, {}}}) {}
};

INSTANTIATE_TEST_SUITE_P(All,
                         QuicSessionPoolAsyncDnsJobProactivePoolingTest,
                         ::testing::Bool(),
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return info.param ? "AsyncQuicSession"
                                             : "SyncQuicSession";
                         });

class QuicSessionPoolAsyncDnsJobOptimisticDnsProactivePoolingTest
    : public QuicSessionPoolAsyncDnsJobTest {
 protected:
  QuicSessionPoolAsyncDnsJobOptimisticDnsProactivePoolingTest()
      : QuicSessionPoolAsyncDnsJobTest(
            EnabledFeatures({features::kOptimisticDnsForQuic,
                             features::kProactiveIpPoolingForInFlightJobs}),
            DisabledFeatures(),
            {{features::kAsyncDnsQuicJob, {}}}) {}
};

INSTANTIATE_TEST_SUITE_P(
    All,
    QuicSessionPoolAsyncDnsJobOptimisticDnsProactivePoolingTest,
    ::testing::Bool(),
    [](const ::testing::TestParamInfo<bool>& info) {
      return info.param ? "AsyncQuicSession" : "SyncQuicSession";
    });

class QuicSessionPoolAsyncDnsJobOptimisticDnsPostHandshakePoolingTest
    : public QuicSessionPoolAsyncDnsJobTest {
 protected:
  QuicSessionPoolAsyncDnsJobOptimisticDnsPostHandshakePoolingTest()
      : QuicSessionPoolAsyncDnsJobTest(
            EnabledFeatures({features::kOptimisticDnsForQuic,
                             features::kPostHandshakeIpPoolingAllEndpoints}),
            DisabledFeatures({features::kProactiveIpPoolingForInFlightJobs}),
            {{features::kAsyncDnsQuicJob, {}}}) {}
};

INSTANTIATE_TEST_SUITE_P(
    All,
    QuicSessionPoolAsyncDnsJobOptimisticDnsPostHandshakePoolingTest,
    ::testing::Bool(),
    [](const ::testing::TestParamInfo<bool>& info) {
      return info.param ? "AsyncQuicSession" : "SyncQuicSession";
    });

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsPostHandshakePoolingTest,
       PostHandshakeStaleAttemptDoesNotPoolAcrossStaleNonPeerEndpoints) {
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  const GURL kUrl1(kDefaultUrl);
  const GURL kUrl2(kServer2Url);
  const url::SchemeHostPort kOrigin1(kUrl1);
  const url::SchemeHostPort kOrigin2(kUrl2);

  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);
  ProofVerifyDetailsChromium verify_details2 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details2);

  MockQuicData socket_data1(version_);
  socket_data1.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data1.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data1.AddSocketDataToFactory(socket_factory_.get());

  // `kOrigin2` completes its handshake on `kIpv4Addr2` while its DNS request
  // is still stale (`IsStaleWhileRefreshing() == true`). It must NOT pool onto
  // `kOrigin1`'s active session on `kIpv4Addr1` via the stale non-peer IP.
  client_maker_.Reset();
  MockQuicData socket_data2(version_);
  socket_data2.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data2.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data2.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder1(this);
  builder1.destination = kOrigin1;
  builder1.url = kUrl1;
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback callback2;
  RequestBuilder builder2(this);
  builder2.destination = kOrigin2;
  builder2.url = kUrl2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request1->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request1->set_crypto_ready(true);
  endpoint_request1->CallOnServiceEndpointRequestFinished(OK);

  endpoint_request2->set_is_stale_while_refreshing(true);
  endpoint_request2->add_endpoint(MakeUsableEndpoint(kIpv4Addr2, kIpv4Addr1));
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointsUpdated();

  crypto_client_stream_factory_.WaitForStreams(2);
  ASSERT_EQ(2u, crypto_client_stream_factory_.streams().size());

  // Activate `kOrigin1` on `kIpv4Addr1`.
  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  // Complete `kOrigin2`'s stale attempt on `kIpv4Addr2` before fresh DNS
  // arrives. `EndpointConnector::GetResolvedIpEndpoints()` must return `{}`
  // while `IsStaleWhileRefreshing()` is true, falling back to `{peer_address}`
  // (`kIpv4Addr2`) and activating its own session instead of pooling onto
  // `kOrigin1`.
  crypto_client_stream_factory_.streams()[1]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback2.WaitForResult(), IsOk());

  std::unique_ptr<QuicChromiumClientSession::Handle> handle1 =
      builder1.request.ReleaseSessionHandle();
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      builder2.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle1);
  ASSERT_TRUE(handle2);
  EXPECT_FALSE(handle1->SharesSameSession(*handle2));

  socket_data1.ExpectAllReadDataConsumed();
  socket_data1.ExpectAllWriteDataConsumed();
  socket_data2.ExpectAllReadDataConsumed();
  socket_data2.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsPostHandshakePoolingTest,
       PromotedStaleAttemptUsesFreshDnsAliasesAtConfirmConnection) {
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  const GURL kUrl1(kDefaultUrl);
  const GURL kUrl2(kServer2Url);
  const url::SchemeHostPort kOrigin1(kUrl1);
  const url::SchemeHostPort kOrigin2(kUrl2);

  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);
  ProofVerifyDetailsChromium verify_details2 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details2);

  MockQuicData socket_data1(version_);
  socket_data1.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data1.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data1.AddSocketDataToFactory(socket_factory_.get());

  // `kOrigin2`'s stale attempt is promoted when fresh DNS arrives, and then
  // pools post-handshake onto `kOrigin1` using fresh endpoints + fresh aliases.
  client_maker_.Reset();
  MockQuicData socket_data2(version_);
  socket_data2.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data2.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket(1));
  socket_data2.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(2)
          .AddConnectionCloseFrame(quic::QUIC_CONNECTION_IP_POOLED,
                                   "An active session exists for the given IP.")
          .Build());
  socket_data2.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder1(this);
  builder1.destination = kOrigin1;
  builder1.url = kUrl1;
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback callback2;
  RequestBuilder builder2(this);
  builder2.destination = kOrigin2;
  builder2.url = kUrl2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  // `kOrigin1` starts handshake on `kIpv4Addr1`.
  endpoint_request1->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request1->set_aliases({"stale_unused_origin1.example.org"});
  endpoint_request1->set_crypto_ready(true);
  endpoint_request1->CallOnServiceEndpointRequestFinished(OK);

  // `kOrigin2` starts an optimistic stale attempt on `kIpv4Addr2` with stale
  // DNS alias `"stale.example.org"`.
  endpoint_request2->set_is_stale_while_refreshing(true);
  endpoint_request2->add_endpoint(MakeUsableEndpoint(kIpv4Addr2));
  endpoint_request2->set_aliases({"stale.example.org"});
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointsUpdated();

  crypto_client_stream_factory_.WaitForStreams(2);
  ASSERT_EQ(2u, crypto_client_stream_factory_.streams().size());

  // Fresh DNS arrives for `kOrigin2` while `kOrigin1` is still in handshake,
  // promoting the `kIpv4Addr2` attempt into `fresh_state_.primary_connector`
  // with fresh endpoints `{kIpv4Addr2, kIpv4Addr1}` and fresh alias
  // `"fresh.example.org"`.
  endpoint_request2->set_is_stale_while_refreshing(false);
  endpoint_request2->set_endpoints(
      {MakeUsableEndpoint(kIpv4Addr2, kIpv4Addr1)});
  endpoint_request2->set_aliases({"fresh.example.org"});
  endpoint_request2->CallOnServiceEndpointRequestFinished(OK);

  // Now `kOrigin1` activates on `kIpv4Addr1`, followed by `kOrigin2`'s promoted
  // attempt finishing its handshake on `kIpv4Addr2`.
  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  crypto_client_stream_factory_.streams()[1]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback2.WaitForResult(), IsOk());

  std::unique_ptr<QuicChromiumClientSession::Handle> handle1 =
      builder1.request.ReleaseSessionHandle();
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      builder2.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle1);
  ASSERT_TRUE(handle2);
  EXPECT_TRUE(handle1->SharesSameSession(*handle2));
  EXPECT_THAT(
      handle2->GetDnsAliasesForSessionKey(builder2.request.session_key()),
      testing::ElementsAre("fresh.example.org"));

  socket_data1.ExpectAllReadDataConsumed();
  socket_data1.ExpectAllWriteDataConsumed();
  socket_data2.ExpectAllReadDataConsumed();
  socket_data2.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsPostHandshakePoolingTest,
       PromotedStaleAttemptActivatesSessionWithFreshDnsAliases) {
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  const GURL kUrl(kDefaultUrl);
  const url::SchemeHostPort kOrigin(kUrl);

  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  builder.destination = kOrigin;
  builder.url = kUrl;
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  // Start an optimistic stale attempt on `kIpv4Addr1` with
  // `"stale.example.org"`.
  endpoint_request->set_is_stale_while_refreshing(true);
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_aliases({"stale.example.org"});
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  crypto_client_stream_factory_.WaitForStreams(1);
  ASSERT_EQ(1u, crypto_client_stream_factory_.streams().size());

  // Fresh DNS finishes on `kIpv4Addr1` with `"fresh.example.org"`, promoting
  // the in-flight attempt before `DoConfirmConnection()` activates the session.
  endpoint_request->set_is_stale_while_refreshing(false);
  endpoint_request->set_endpoints({MakeUsableEndpoint(kIpv4Addr1)});
  endpoint_request->set_aliases({"fresh.example.org"});
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      builder.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle);
  EXPECT_THAT(handle->GetDnsAliasesForSessionKey(builder.request.session_key()),
              testing::ElementsAre("fresh.example.org"));

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsPostHandshakePoolingTest,
       PromotedStaleAttemptClearsStaleDnsAliasesWhenFreshResultHasNoAliases) {
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  const GURL kUrl(kDefaultUrl);
  const url::SchemeHostPort kOrigin(kUrl);

  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  builder.destination = kOrigin;
  builder.url = kUrl;
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  // Start an optimistic stale attempt on `kIpv4Addr1` with
  // `"stale.example.org"`.
  endpoint_request->set_is_stale_while_refreshing(true);
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_aliases({"stale.example.org"});
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  crypto_client_stream_factory_.WaitForStreams(1);
  ASSERT_EQ(1u, crypto_client_stream_factory_.streams().size());

  // Fresh DNS finishes on `kIpv4Addr1` with an empty alias set (`{}`).
  // `DoConfirmConnection()` must activate with `{}` rather than falling back to
  // the outdated `"stale.example.org"` snapshot.
  endpoint_request->set_is_stale_while_refreshing(false);
  endpoint_request->set_endpoints({MakeUsableEndpoint(kIpv4Addr1)});
  endpoint_request->set_aliases({});
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      builder.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle);
  EXPECT_THAT(handle->GetDnsAliasesForSessionKey(builder.request.session_key()),
              testing::IsEmpty());

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsPostHandshakePoolingTest,
       StaleAttemptIgnoresUnreadyIntermediateDnsAliases) {
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  const GURL kUrl(kDefaultUrl);
  const url::SchemeHostPort kOrigin(kUrl);

  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);

  MockQuicData socket_data(version_);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  builder.destination = kOrigin;
  builder.url = kUrl;
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  // Start an optimistic stale attempt on `kIpv4Addr1` with
  // `"stale.example.org"`.
  endpoint_request->set_is_stale_while_refreshing(true);
  endpoint_request->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request->set_aliases({"stale.example.org"});
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  crypto_client_stream_factory_.WaitForStreams(1);
  ASSERT_EQ(1u, crypto_client_stream_factory_.streams().size());

  // Simulate an intermediate `A`/`AAAA` update clearing
  // `IsStaleWhileRefreshing` before `HTTPS` finishes (`EndpointsCryptoReady()
  // == false`). Because the endpoints are not crypto-ready yet,
  // `GetDnsAliases()` must return `nullptr` rather than exposing unfinalized
  // intermediate aliases.
  endpoint_request->set_is_stale_while_refreshing(false);
  endpoint_request->set_crypto_ready(false);
  endpoint_request->set_aliases({"unready.example.org"});
  endpoint_request->CallOnServiceEndpointsUpdated();

  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      builder.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle);
  EXPECT_THAT(handle->GetDnsAliasesForSessionKey(builder.request.session_key()),
              testing::ElementsAre("stale.example.org"));

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobProactivePoolingTest,
       ProactiveIpPoolingCancelsInFlightJobAcrossResolvedEndpoints) {
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);
  Initialize();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  const GURL kUrl1(kDefaultUrl);
  const GURL kUrl2(kServer2Url);
  const url::SchemeHostPort kOrigin1(kUrl1);
  const url::SchemeHostPort kOrigin2(kUrl2);

  // Simulate two domains returning the same Anycast IPs in different orders:
  // kOrigin1 connects to 192.168.0.1, while kOrigin2 starts connecting to
  // 192.168.0.2 (and also has 192.168.0.1 in its resolved list).
  host_resolver_->rules()->AddIPLiteralRuleWithDnsAliases(
      kOrigin1.host(), "192.168.0.1,192.168.0.2",
      std::vector<std::string>{"alias1.example.org"});
  host_resolver_->rules()->AddIPLiteralRuleWithDnsAliases(
      kOrigin2.host(), "192.168.0.2,192.168.0.1",
      std::vector<std::string>{"alias2.example.org"});

  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);

  MockQuicData socket_data1(version_);
  socket_data1.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data1.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data1.AddSocketDataToFactory(socket_factory_.get());

  // The second attempt is silently cancelled before its handshake completes, so
  // no packets are written on the second socket.
  MockQuicData socket_data2(version_);
  socket_data2.AddReadPauseForever();
  socket_data2.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder1(this);
  builder1.destination = kOrigin1;
  builder1.url = kUrl1;
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback callback2;
  RequestBuilder builder2(this);
  builder2.destination = kOrigin2;
  builder2.url = kUrl2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  crypto_client_stream_factory_.WaitForStreams(2);
  ASSERT_EQ(2u, crypto_client_stream_factory_.streams().size());

  // Complete ONLY the first handshake (connected to 192.168.0.1). The second
  // AsyncDnsJob should proactively cancel its in-flight attempt on 192.168.0.2
  // and pool onto the newly activated session.
  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_THAT(callback2.WaitForResult(), IsOk());

  std::unique_ptr<QuicChromiumClientSession::Handle> handle1 =
      builder1.request.ReleaseSessionHandle();
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      builder2.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle1);
  ASSERT_TRUE(handle2);
  EXPECT_TRUE(handle1->SharesSameSession(*handle2));
  EXPECT_THAT(
      handle1->GetDnsAliasesForSessionKey(builder1.request.session_key()),
      testing::ElementsAre("alias1.example.org"));
  EXPECT_THAT(
      handle2->GetDnsAliasesForSessionKey(builder2.request.session_key()),
      testing::ElementsAre("alias2.example.org"));

  socket_data1.ExpectAllReadDataConsumed();
  socket_data1.ExpectAllWriteDataConsumed();
  socket_data2.ExpectAllReadDataConsumed();
  socket_data2.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsProactivePoolingTest,
       ProactiveIpPoolingWaitsWhileStaleDnsRefreshing) {
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  const GURL kUrl1(kDefaultUrl);
  const GURL kUrl2(kServer2Url);
  const url::SchemeHostPort kOrigin1(kUrl1);
  const url::SchemeHostPort kOrigin2(kUrl2);

  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);
  ProofVerifyDetailsChromium verify_details2 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details2);

  MockQuicData socket_data1(version_);
  socket_data1.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data1.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data1.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data2(version_);
  socket_data2.AddReadPauseForever();
  socket_data2.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder1(this);
  builder1.destination = kOrigin1;
  builder1.url = kUrl1;
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback callback2;
  RequestBuilder builder2(this);
  builder2.destination = kOrigin2;
  builder2.url = kUrl2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  // `kOrigin1` resolves freshly to `kIpv4Addr1` and starts its handshake.
  endpoint_request1->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request1->set_crypto_ready(true);
  endpoint_request1->CallOnServiceEndpointRequestFinished(OK);

  // `kOrigin2` receives STALE cached endpoints (`kIpv4Addr2`, `kIpv4Addr1`)
  // while fresh DNS is still refreshing, starting an optimistic stale attempt
  // on `kIpv4Addr2`.
  endpoint_request2->set_is_stale_while_refreshing(true);
  endpoint_request2->set_endpoints(
      {MakeUsableEndpoint(kIpv4Addr2, kIpv4Addr1)});
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointsUpdated();

  crypto_client_stream_factory_.WaitForStreams(2);
  ASSERT_EQ(2u, crypto_client_stream_factory_.streams().size());

  // Activate `kOrigin1` on `kIpv4Addr1`. Because `endpoint_request2` is still
  // stale-while-refreshing, `IsEndpointInFreshList()` returns false and
  // `kOrigin2` waits for fresh DNS rather than proactively pooling via a stale
  // DNS record.
  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(callback2.have_result());

  // Once fresh DNS confirms `kIpv4Addr1`, `kOrigin2` pools onto `kOrigin1`'s
  // active session immediately.
  ASSERT_TRUE(endpoint_request2);
  endpoint_request2->set_is_stale_while_refreshing(false);
  endpoint_request2->set_endpoints(
      {MakeUsableEndpoint(kIpv4Addr2, kIpv4Addr1)});
  endpoint_request2->set_aliases({"fresh.example.org"});
  endpoint_request2->CallOnServiceEndpointRequestFinished(OK);
  EXPECT_THAT(callback2.WaitForResult(), IsOk());

  std::unique_ptr<QuicChromiumClientSession::Handle> handle1 =
      builder1.request.ReleaseSessionHandle();
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      builder2.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle1);
  ASSERT_TRUE(handle2);
  EXPECT_TRUE(handle1->SharesSameSession(*handle2));

  socket_data1.ExpectAllReadDataConsumed();
  socket_data1.ExpectAllWriteDataConsumed();
  socket_data2.ExpectAllReadDataConsumed();
  socket_data2.ExpectAllWriteDataConsumed();
}

TEST_P(
    QuicSessionPoolAsyncDnsJobProactivePoolingTest,
    ProactiveIpPoolingPreservesServerNetworkStatsAndSkipsHandshakeFailureMetrics) {
  const GURL kUrl1(kDefaultUrl);
  const GURL kUrl2(kServer2Url);
  const url::SchemeHostPort kOrigin1(kUrl1);
  const url::SchemeHostPort kOrigin2(kUrl2);

  ServerNetworkStats initial_stats;
  initial_stats.srtt = base::Milliseconds(42);
  http_server_properties_->SetServerNetworkStats(
      kOrigin2, NetworkAnonymizationKey(), initial_stats);

  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);
  Initialize();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  host_resolver_->rules()->AddIPLiteralRuleWithDnsAliases(
      kOrigin1.host(), "192.168.0.1,192.168.0.2",
      std::vector<std::string>{"alias1.example.org"});
  host_resolver_->rules()->AddIPLiteralRuleWithDnsAliases(
      kOrigin2.host(), "192.168.0.2,192.168.0.1",
      std::vector<std::string>{"alias2.example.org"});

  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);

  MockQuicData socket_data1(version_);
  socket_data1.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data1.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data1.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data2(version_);
  socket_data2.AddReadPauseForever();
  socket_data2.AddSocketDataToFactory(socket_factory_.get());

  base::HistogramTester histograms;

  RequestBuilder builder1(this);
  builder1.destination = kOrigin1;
  builder1.url = kUrl1;
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback callback2;
  RequestBuilder builder2(this);
  builder2.destination = kOrigin2;
  builder2.url = kUrl2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  crypto_client_stream_factory_.WaitForStreams(2);
  ASSERT_EQ(2u, crypto_client_stream_factory_.streams().size());

  // Activate `kOrigin1` on 192.168.0.1. `kOrigin2`'s AsyncDnsJob cancels its
  // active EndpointConnector via `CancelForPooling()` with
  // `QUIC_CONNECTION_IP_POOLED`.
  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_THAT(callback2.WaitForResult(), IsOk());

  std::unique_ptr<QuicChromiumClientSession::Handle> handle1 =
      builder1.request.ReleaseSessionHandle();
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      builder2.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle1);
  ASSERT_TRUE(handle2);
  EXPECT_TRUE(handle1->SharesSameSession(*handle2));

  const ServerNetworkStats* preserved_stats =
      http_server_properties_->GetServerNetworkStats(kOrigin2,
                                                     NetworkAnonymizationKey());
  ASSERT_TRUE(preserved_stats);
  EXPECT_EQ(base::Milliseconds(42), preserved_stats->srtt);
  histograms.ExpectUniqueSample(
      "Net.QuicSession.ConnectionCloseErrorCodeClient.HandshakeNotConfirmed",
      quic::QUIC_CONNECTION_IP_POOLED, 1);
  histograms.ExpectTotalCount(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.IpPooled.First.IPv4", 1);
  histograms.ExpectTotalCount(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Canceled.First.IPv4", 0);
  histograms.ExpectTotalCount(
      "Net.QuicSession.ConnectionClose.HandshakeNotConfirmed.Reason", 0);
  histograms.ExpectTotalCount(
      "Net.QuicSession.CryptoRetransmitCount.HandshakeNotConfirmed", 0);
  histograms.ExpectTotalCount("Net.QuicHandshakeNotConfirmedNumPacketsReceived",
                              0);

  socket_data1.ExpectAllReadDataConsumed();
  socket_data1.ExpectAllWriteDataConsumed();
  socket_data2.ExpectAllReadDataConsumed();
  socket_data2.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobProactivePoolingTest,
       SameKeySessionActivationCancelsConnectorWithCanceledErrorCode) {
  class SimpleAttemptDelegate : public QuicSessionAttempt::Delegate {
   public:
    SimpleAttemptDelegate(QuicSessionPool* pool,
                          QuicSessionAliasKey key,
                          IPEndPoint endpoint)
        : pool_(pool), key_(std::move(key)), endpoint_(endpoint) {}

    QuicSessionPool* GetQuicSessionPool() override { return pool_; }
    const QuicSessionAliasKey& GetKey() override { return key_; }
    const NetLogWithSource& GetNetLog() override { return net_log_; }
    std::vector<IPEndPoint> GetResolvedIpEndpoints() const override {
      return {endpoint_};
    }

   private:
    raw_ptr<QuicSessionPool> pool_;
    QuicSessionAliasKey key_;
    IPEndPoint endpoint_;
    NetLogWithSource net_log_;
  };

  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);
  Initialize();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  const GURL kUrl(kDefaultUrl);
  const url::SchemeHostPort kOrigin(kUrl);
  const IPEndPoint kEndpoint(*IPAddress::FromIPLiteral("192.168.0.1"),
                             kOrigin.port());
  host_resolver_->rules()->AddIPLiteralRule(kOrigin.host(), "192.168.0.1", "");

  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);
  ProofVerifyDetailsChromium verify_details2 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details2);

  // Socket 1 belongs to a concurrent `QuicSessionAttempt` (started before
  // `AsyncDnsJob` so `!HasActiveJob(session_key)` holds at
  // `CreateSessionAttempt()` time) that activates first.
  MockQuicData socket_data1(version_);
  socket_data1.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data1.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data1.AddSocketDataToFactory(socket_factory_.get());

  // Socket 2 belongs to `AsyncDnsJob`'s in-flight `EndpointConnector` (paused
  // mid-handshake).
  MockQuicData socket_data2(version_);
  socket_data2.AddReadPauseForever();
  socket_data2.AddSocketDataToFactory(socket_factory_.get());

  base::HistogramTester histograms;

  QuicSessionKey session_key(
      kOrigin.host(), kOrigin.port(), PRIVACY_MODE_DISABLED,
      ProxyChain::Direct(), SessionUsage::kDestination, SocketTag(),
      NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
      /*require_dns_https_alpn=*/false,
      /*disable_cert_verification_network_fetches=*/false,
      handles::kInvalidNetworkHandle);
  QuicSessionAliasKey alias_key(kOrigin, session_key);
  SimpleAttemptDelegate attempt_delegate(pool_.get(), alias_key, kEndpoint);
  QuicEndpoint quic_endpoint(version_, kEndpoint, ConnectionEndpointMetadata());
  std::unique_ptr<QuicSessionAttempt> external_attempt =
      pool_->CreateSessionAttempt(
          &attempt_delegate, session_key, quic_endpoint,
          /*cert_verify_flags=*/0, /*dns_resolution_start_time=*/{},
          /*dns_resolution_end_time=*/{},
          /*dns_resolution_details=*/std::nullopt,
          /*use_dns_aliases=*/false, /*dns_aliases=*/{},
          MultiplexedSessionCreationInitiator::kUnknown,
          /*connection_management_config=*/std::nullopt, /*is_stale=*/false);
  TestCompletionCallback attempt_callback;
  EXPECT_THAT(external_attempt->Start(attempt_callback.callback()),
              IsError(ERR_IO_PENDING));

  crypto_client_stream_factory_.WaitForStreams(1);
  ASSERT_EQ(1u, crypto_client_stream_factory_.streams().size());

  RequestBuilder builder(this);
  builder.destination = kOrigin;
  builder.url = kUrl;
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));
  ASSERT_EQ(session_key, builder.request.session_key());

  crypto_client_stream_factory_.WaitForStreams(2);
  ASSERT_EQ(2u, crypto_client_stream_factory_.streams().size());

  // Activate the exact-key `external_attempt`. `AsyncDnsJob` completes
  // immediately via `OnSessionActivatedForIp()`
  // (`SuccessSource::kActiveSession`) without advancing mock time, so its
  // in-flight connector must record `AttemptTime.Canceled` +
  // `QUIC_CONNECTION_CANCELLED` rather than `AttemptTime.IpPooled` +
  // `QUIC_CONNECTION_IP_POOLED`.
  const base::TimeTicks before_activation = base::TimeTicks::Now();
  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(attempt_callback.WaitForResult(), IsOk());
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  EXPECT_EQ(base::TimeTicks::Now(), before_activation);

  histograms.ExpectUniqueSample(
      "Net.QuicSession.ConnectionCloseErrorCodeClient.HandshakeNotConfirmed",
      quic::QUIC_CONNECTION_CANCELLED, 1);
  histograms.ExpectTotalCount(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Canceled.First.IPv4", 1);
  histograms.ExpectTotalCount(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.IpPooled.First.IPv4", 0);
  histograms.ExpectTotalCount(
      "Net.QuicSession.ConnectionClose.HandshakeNotConfirmed.Reason", 1);

  socket_data1.ExpectAllReadDataConsumed();
  socket_data1.ExpectAllWriteDataConsumed();
  socket_data2.ExpectAllReadDataConsumed();
  socket_data2.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobProactivePoolingTest,
       NonProactiveDnsUpdateIpPoolingPreservesBaselineCancellationMetrics) {
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request1 =
      fake_resolver_.AddFakeRequest();
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request2 =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);

  const GURL kUrl1(kDefaultUrl);
  const GURL kUrl2(kServer2Url);
  const url::SchemeHostPort kOrigin1(kUrl1);
  const url::SchemeHostPort kOrigin2(kUrl2);

  ProofVerifyDetailsChromium verify_details1 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details1);
  ProofVerifyDetailsChromium verify_details2 = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details2);

  MockQuicData socket_data1(version_);
  socket_data1.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data1.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data1.AddSocketDataToFactory(socket_factory_.get());

  MockQuicData socket_data2(version_);
  socket_data2.AddReadPauseForever();
  socket_data2.AddSocketDataToFactory(socket_factory_.get());

  base::HistogramTester histograms;

  RequestBuilder builder1(this);
  builder1.destination = kOrigin1;
  builder1.url = kUrl1;
  EXPECT_THAT(builder1.CallRequest(), IsError(ERR_IO_PENDING));

  TestCompletionCallback callback2;
  RequestBuilder builder2(this);
  builder2.destination = kOrigin2;
  builder2.url = kUrl2;
  builder2.callback = callback2.callback();
  EXPECT_THAT(builder2.CallRequest(), IsError(ERR_IO_PENDING));

  // `kOrigin1` resolves to `kIpv4Addr1` and starts its handshake.
  endpoint_request1->add_endpoint(MakeUsableEndpoint(kIpv4Addr1));
  endpoint_request1->set_crypto_ready(true);
  endpoint_request1->CallOnServiceEndpointRequestFinished(OK);

  // `kOrigin2` initially receives only `kIpv4Addr2` and starts an in-flight
  // attempt on `kIpv4Addr2`.
  endpoint_request2->set_endpoints({MakeUsableEndpoint(kIpv4Addr2)});
  endpoint_request2->set_crypto_ready(true);
  endpoint_request2->CallOnServiceEndpointsUpdated();

  crypto_client_stream_factory_.WaitForStreams(2);
  ASSERT_EQ(2u, crypto_client_stream_factory_.streams().size());

  // Activate `kOrigin1` on `kIpv4Addr1`. Because `endpoint_request2` does not
  // yet contain `kIpv4Addr1`, proactive IP pooling does not match.
  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(callback2.have_result());

  // Now `endpoint_request2` finishes DNS with `kIpv4Addr1` added, pooling
  // eagerly onto `kOrigin1` via `ProcessServiceEndpointResults()` ->
  // `MaybePoolToExistingSession()` rather than proactive IP pooling. Its
  // cancelled in-flight connector must record baseline
  // cancellation metrics (`AttemptTime.Canceled`, `QUIC_CONNECTION_CANCELLED`,
  // and `HandshakeNotConfirmed.Reason`) rather than `AttemptTime.IpPooled`.
  ASSERT_TRUE(endpoint_request2);
  endpoint_request2->set_endpoints(
      {MakeUsableEndpoint(kIpv4Addr2, kIpv4Addr1)});
  endpoint_request2->CallOnServiceEndpointRequestFinished(OK);
  EXPECT_THAT(callback2.WaitForResult(), IsOk());

  std::unique_ptr<QuicChromiumClientSession::Handle> handle1 =
      builder1.request.ReleaseSessionHandle();
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      builder2.request.ReleaseSessionHandle();
  ASSERT_TRUE(handle1);
  ASSERT_TRUE(handle2);
  EXPECT_TRUE(handle1->SharesSameSession(*handle2));

  histograms.ExpectUniqueSample(
      "Net.QuicSession.ConnectionCloseErrorCodeClient.HandshakeNotConfirmed",
      quic::QUIC_CONNECTION_CANCELLED, 1);
  histograms.ExpectTotalCount(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.Canceled.First.IPv4", 1);
  histograms.ExpectTotalCount(
      "Net.QuicSession.AsyncDnsJob.AttemptTime.IpPooled.First.IPv4", 0);
  histograms.ExpectTotalCount(
      "Net.QuicSession.ConnectionClose.HandshakeNotConfirmed.Reason", 1);

  socket_data1.ExpectAllReadDataConsumed();
  socket_data1.ExpectAllWriteDataConsumed();
  socket_data2.ExpectAllReadDataConsumed();
  socket_data2.ExpectAllWriteDataConsumed();
}

class QuicSessionPoolAsyncDnsJobV6ToV4MigrationTest
    : public QuicSessionPoolAsyncDnsJobTest {
 protected:
  QuicSessionPoolAsyncDnsJobV6ToV4MigrationTest()
      : QuicSessionPoolAsyncDnsJobTest(
            EnabledFeatures({features::kEnableQuicV6ToV4Migration}),
            DisabledFeatures(),
            {{features::kAsyncDnsQuicJob, {}}}) {}
};

INSTANTIATE_TEST_SUITE_P(All,
                         QuicSessionPoolAsyncDnsJobV6ToV4MigrationTest,
                         ::testing::Bool(),
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return info.param ? "AsyncQuicSession"
                                             : "SyncQuicSession";
                         });

TEST_P(QuicSessionPoolAsyncDnsJobV6ToV4MigrationTest,
       FallbackIpv4AddressPopulatedWhenARecordArrivesDuringAttempt) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddConnect(SYNCHRONOUS, OK);
  ipv6_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  ipv6_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  // 1. AAAA record arrives first; IPv6 attempt starts without an IPv4 fallback.
  endpoint_request->add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    TestCompletionCallback creation_callback;
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  ASSERT_TRUE(GetPendingSession(kDefaultDestination));
  EXPECT_FALSE(GetPendingSession(kDefaultDestination)
                   ->fallback_ipv4_peer_address()
                   .has_value());

  // 2. A record arrives while the IPv6 handshake is still in flight.
  endpoint_request->set_endpoints(
      {MakeUsableDualEndpoint(kIpv6Addr1, kIpv4Addr1)});
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 1u);
  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  QuicChromiumClientSession* session = GetActiveSession(kDefaultDestination);
  ASSERT_TRUE(session);
  EXPECT_EQ(ToIPEndPoint(session->peer_address()), MakeIPEndPoint(kIpv6Addr1));
  ASSERT_TRUE(session->fallback_ipv4_peer_address().has_value());
  EXPECT_EQ(ToIPEndPoint(*session->fallback_ipv4_peer_address()),
            MakeIPEndPoint(kIpv4Addr1));

  ipv6_data.ExpectAllReadDataConsumed();
  ipv6_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobV6ToV4MigrationTest,
       FallbackIpv4AddressPopulatedWhenDualEndpointAvailableAtAttemptStart) {
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData ipv6_data(version_);
  ipv6_data.AddConnect(SYNCHRONOUS, OK);
  ipv6_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  ipv6_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  ipv6_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  endpoint_request->add_endpoint(
      MakeUsableDualEndpoint(kIpv6Addr1, kIpv4Addr1));
  endpoint_request->set_crypto_ready(true);
  endpoint_request->CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    TestCompletionCallback creation_callback;
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        creation_callback.callback()));
    EXPECT_THAT(creation_callback.WaitForResult(), IsError(ERR_IO_PENDING));
  }

  ASSERT_TRUE(GetPendingSession(kDefaultDestination));
  ASSERT_TRUE(GetPendingSession(kDefaultDestination)
                  ->fallback_ipv4_peer_address()
                  .has_value());
  EXPECT_EQ(ToIPEndPoint(*GetPendingSession(kDefaultDestination)
                              ->fallback_ipv4_peer_address()),
            MakeIPEndPoint(kIpv4Addr1));

  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  ASSERT_EQ(crypto_client_stream_factory_.streams().size(), 1u);
  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();

  EXPECT_THAT(callback_.WaitForResult(), IsOk());
  QuicChromiumClientSession* session = GetActiveSession(kDefaultDestination);
  ASSERT_TRUE(session);
  EXPECT_EQ(ToIPEndPoint(session->peer_address()), MakeIPEndPoint(kIpv6Addr1));
  ASSERT_TRUE(session->fallback_ipv4_peer_address().has_value());
  EXPECT_EQ(ToIPEndPoint(*session->fallback_ipv4_peer_address()),
            MakeIPEndPoint(kIpv4Addr1));

  ipv6_data.ExpectAllReadDataConsumed();
  ipv6_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
       UsedAnswerAndOptimisticDnsMetrics) {
  base::HistogramTester histogram_tester;
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  MockQuicData socket_data(version_);
  socket_data.AddConnect(SYNCHRONOUS, OK);
  socket_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  socket_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  socket_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  HostCache::EntryStaleness staleness;
  staleness.age = base::Seconds(90);
  staleness.original_ttl = base::Seconds(60);
  staleness.expired_by = base::Seconds(30);
  staleness.network_changes = 1;
  endpoint_request->set_stale_info(staleness)
      .set_is_stale_while_refreshing(true)
      .add_endpoint(MakeUsableEndpoint(kIpv4Addr1))
      .set_crypto_ready(true)
      .CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // Fresh DNS arrives with the same IP while the stale attempt is in flight.
  endpoint_request->ClearStaleInfo()
      .set_is_stale_while_refreshing(false)
      .set_endpoints({MakeUsableEndpoint(kIpv4Addr1)})
      .CallOnServiceEndpointRequestFinished(OK);

  crypto_client_stream_factory_.last_stream()
      ->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  histogram_tester.ExpectUniqueSample(
      "Net.DNS.UsedAnswer.Quic.FreshnessStatus",
      HostCache::UsedAnswerFreshnessStatus::kExpiredCacheConfirmedByFreshDns,
      1);
  histogram_tester.ExpectUniqueTimeSample("Net.DNS.UsedAnswer.Quic.Age",
                                          base::Seconds(90), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.DNS.UsedAnswer.Quic.Age.ExpiredCacheConfirmedByFreshDns",
      base::Seconds(90), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.DNS.UsedAnswer.Quic.ExpiredCache.ExpiredBy", base::Seconds(30), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.DNS.UsedAnswer.Quic.ExpiredCache.ExpiredBy.ConfirmedByFreshDns",
      base::Seconds(30), 1);
  histogram_tester.ExpectUniqueSample(
      "Net.DNS.UsedAnswer.Quic.ExpiredCache.NetworkChanges", 1, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.DNS.OptimisticDns.Quic.StaleIpMatchFreshDns.Age.Matched",
      base::Seconds(90), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.DNS.OptimisticDns.Quic.StaleIpMatchFreshDns.ExpiredBy.Matched",
      base::Seconds(30), 1);

  socket_data.ExpectAllReadDataConsumed();
  socket_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicSessionPoolAsyncDnsJobOptimisticDnsTest,
       StaggeredFreshDnsPromotesWithoutPrematureDivergence) {
  base::HistogramTester histogram_tester;
  base::WeakPtr<FakeServiceEndpointRequest> endpoint_request =
      fake_resolver_.AddFakeRequest();
  InitializeWithFakeResolver();
  pool_->set_has_quic_ever_worked_on_current_network(true);
  ProofVerifyDetailsChromium verify_details = DefaultProofVerifyDetails();
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details);
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ASYNC_ZERO_RTT);

  // Stale IPv6 attempt will succeed.
  MockQuicData stale_ipv6_data(version_);
  stale_ipv6_data.AddConnect(SYNCHRONOUS, OK);
  stale_ipv6_data.AddReadPauseForever();
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_FORWARD_SECURE);
  stale_ipv6_data.AddWrite(SYNCHRONOUS, ConstructInitialSettingsPacket());
  stale_ipv6_data.AddSocketDataToFactory(socket_factory_.get());
  client_maker_.Reset();

  // Fresh IPv4 attempt will hang in handshake and be canceled.
  MockQuicData fresh_ipv4_data(version_);
  fresh_ipv4_data.AddConnect(SYNCHRONOUS, OK);
  fresh_ipv4_data.AddReadPauseForever();
  fresh_ipv4_data.AddSocketDataToFactory(socket_factory_.get());

  RequestBuilder builder(this);
  EXPECT_THAT(builder.CallRequest(), IsError(ERR_IO_PENDING));

  HostCache::EntryStaleness staleness;
  staleness.age = base::Seconds(90);
  staleness.original_ttl = base::Seconds(60);
  staleness.expired_by = base::Seconds(30);
  endpoint_request->set_stale_info(staleness)
      .set_is_stale_while_refreshing(true)
      .add_endpoint(MakeUsableV6Endpoint(kIpv6Addr1))
      .set_crypto_ready(true)
      .CallOnServiceEndpointsUpdated();

  if (async_quic_session()) {
    TestCompletionCallback stale_creation_callback;
    EXPECT_TRUE(builder.request.WaitForQuicSessionCreation(
        stale_creation_callback.callback()));
    EXPECT_THAT(stale_creation_callback.WaitForResult(),
                IsError(ERR_IO_PENDING));
  }

  // Partial fresh DNS update arrives with only IPv4.
  endpoint_request->ClearStaleInfo()
      .set_is_stale_while_refreshing(false)
      .set_endpoints({MakeUsableEndpoint(kIpv4Addr1)})
      .CallOnServiceEndpointsUpdated();

  // No divergence metric should have been recorded on the partial update.
  histogram_tester.ExpectTotalCount(
      "Net.DNS.OptimisticDns.Quic.StaleIpMatchFreshDns.Age.Diverged", 0);

  // Subsequent fresh DNS update includes the matching IPv6 endpoint.
  endpoint_request->set_endpoints(
      {MakeUsableEndpoint(kIpv4Addr1), MakeUsableV6Endpoint(kIpv6Addr1)});
  endpoint_request->CallOnServiceEndpointRequestFinished(OK);

  if (async_quic_session()) {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  ASSERT_GE(crypto_client_stream_factory_.streams().size(), 2u);
  crypto_client_stream_factory_.streams()[0]->NotifySessionOneRttKeyAvailable();
  EXPECT_THAT(callback_.WaitForResult(), IsOk());

  histogram_tester.ExpectTotalCount(
      "Net.DNS.OptimisticDns.Quic.StaleIpMatchFreshDns.Age.Diverged", 0);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.DNS.OptimisticDns.Quic.StaleIpMatchFreshDns.Age.Matched",
      base::Seconds(90), 1);
  histogram_tester.ExpectUniqueSample(
      "Net.DNS.UsedAnswer.Quic.FreshnessStatus",
      HostCache::UsedAnswerFreshnessStatus::kExpiredCacheConfirmedByFreshDns,
      1);

  stale_ipv6_data.ExpectAllReadDataConsumed();
  stale_ipv6_data.ExpectAllWriteDataConsumed();
  fresh_ipv4_data.ExpectAllReadDataConsumed();
  fresh_ipv4_data.ExpectAllWriteDataConsumed();
}

}  // namespace net::test
