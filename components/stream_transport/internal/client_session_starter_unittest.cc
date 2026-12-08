// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/stream_transport/internal/client_session_starter.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/check_deref.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/scoped_observation.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/stream_transport/internal/features.h"
#include "components/stream_transport/internal/proto/transport_messages.pb.h"
#include "components/stream_transport/internal/transport_channel_impl.h"
#include "components/stream_transport/internal/transport_message_observer.h"
#include "components/stream_transport/internal/transport_session_impl.h"
#include "components/stream_transport/internal/transport_session_registry_impl.h"
#include "components/stream_transport/internal/upstream_message_client/upstream_message_client.h"
#include "components/stream_transport/internal/upstream_replay_buffer.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_service.h"
#include "components/stream_transport/public/transport_session.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace stream_transport {
namespace {

constexpr char kTestSendSessionMessageEndpoint[] =
    "https://transport.test/v1:sendSessionMessage";

using ::testing::ElementsAre;

browser_actuator::TransportProbe MakeProbe(std::string_view probe_id) {
  browser_actuator::TransportProbe probe;
  probe.mutable_response()->set_probe_id(std::string(probe_id));
  return probe;
}

struct DisableUpstreamReplayFeature {
  DisableUpstreamReplayFeature() {
    feature_list.InitAndDisableFeature(kBrowserActuatorUpstreamReplay);
  }
  base::test::ScopedFeatureList feature_list;
};

class ClientSessionStarterTest : public testing::Test {
 protected:
  ClientSessionStarterTest() : identity_test_env_(&test_url_loader_factory_) {
    test_shared_url_loader_factory_ =
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_);
    identity_test_env_.MakePrimaryAccountAvailable(
        "test@gmail.com", signin::ConsentLevel::kSignin);
    identity_test_env_.SetAutomaticIssueOfAccessTokens(true);

    channel_ = std::make_unique<TransportChannelImpl>(
        std::make_unique<UpstreamMessageClient>(
            test_shared_url_loader_factory_,
            identity_test_env_.identity_manager(),
            GURL(kTestSendSessionMessageEndpoint),
            TRAFFIC_ANNOTATION_FOR_TESTS));
    starter_ = std::make_unique<ClientSessionStarter>(
        channel_.get(), identity_test_env_.identity_manager());
  }

  network::TestURLLoaderFactory& test_url_loader_factory() {
    return test_url_loader_factory_;
  }
  TransportChannelImpl* channel() { return channel_.get(); }
  ClientSessionStarter* starter() { return starter_.get(); }

 private:
  base::test::SingleThreadTaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  signin::IdentityTestEnvironment identity_test_env_;
  scoped_refptr<network::SharedURLLoaderFactory>
      test_shared_url_loader_factory_;
  std::unique_ptr<TransportChannelImpl> channel_;
  std::unique_ptr<ClientSessionStarter> starter_;
};

class ClientSessionStarterUpstreamReplayDisabledTest
    : private DisableUpstreamReplayFeature,
      public ClientSessionStarterTest {};

TEST_F(ClientSessionStarterTest, SeedsSequenceOneInReplayBufferBeforeFlush) {
  class FlushOrderObserver : public TransportMessageObserver {
   public:
    // `channel` must be non-null and outlive this observer.
    explicit FlushOrderObserver(TransportChannelImpl* channel)
        : channel_(CHECK_DEREF(channel)) {}
    void OnDownstreamMessage(std::string_view /*session_id*/,
                             const browser_actuator::ActuatorDownstreamMessage&,
                             DownstreamDeliveryStatus) override {}
    void OnUpstreamMessage(std::string_view session_id,
                           const browser_actuator::ActuatorUpstreamMessage& msg,
                           int http_response_code) override {
      if (http_response_code == 0 && msg.client_sequence_number() == 2) {
        TransportSessionImpl* session =
            channel_->session_registry()->GetSessionImpl(session_id);
        ASSERT_NE(session, nullptr);
        stats_at_seq2_dispatch_ =
            session->replay_buffer_for_testing().GetStats();
        saw_seq2_dispatch_ = true;
      }
    }

    bool saw_seq2_dispatch() const { return saw_seq2_dispatch_; }
    const UpstreamReplayBuffer::Stats& stats_at_seq2_dispatch() const {
      return stats_at_seq2_dispatch_;
    }

   private:
    const raw_ref<TransportChannelImpl> channel_;
    bool saw_seq2_dispatch_ = false;
    UpstreamReplayBuffer::Stats stats_at_seq2_dispatch_;
  };

  FlushOrderObserver observer(channel());
  base::ScopedObservation<TransportChannelImpl, TransportMessageObserver>
      observation(&observer);
  observation.Observe(channel());

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  TransportSession* pending_session =
      starter()->StartClientSession("client_s1", PayloadType::kProbe,
                                    MakeProbe("seq1"), future.GetCallback());
  ASSERT_NE(pending_session, nullptr);

  // Queue seqs 2 and 3 while seq 1 is still in flight.
  ASSERT_TRUE(pending_session
                  ->SendUpstreamMessage(PayloadType::kProbe, MakeProbe("seq2"))
                  .has_value());
  ASSERT_TRUE(pending_session
                  ->SendUpstreamMessage(PayloadType::kProbe, MakeProbe("seq3"))
                  .has_value());

  // Complete seq 1 (and subsequent flushed requests) with HTTP 200.
  test_url_loader_factory().AddResponse(kTestSendSessionMessageEndpoint, "OK",
                                        net::HTTP_OK);

  base::expected<TransportSession*, StartClientSessionError> result =
      future.Take();
  ASSERT_TRUE(result.has_value());
  TransportSessionImpl* session =
      channel()->session_registry()->GetSessionImpl("client_s1");
  ASSERT_NE(session, nullptr);
  EXPECT_EQ(session, result.value());
  EXPECT_EQ(session->client_sequence_number(), 3);

  // At the moment seq 2 was dispatched, seq 1 must already have been seeded in
  // the buffer ahead of seq 2.
  ASSERT_TRUE(observer.saw_seq2_dispatch());
  EXPECT_EQ(observer.stats_at_seq2_dispatch().buffered_entries, 2u);
  EXPECT_EQ(observer.stats_at_seq2_dispatch().oldest_sequence_number, 1);
  EXPECT_EQ(observer.stats_at_seq2_dispatch().newest_sequence_number, 2);

  // Verify seqs 1..3 are retained with intact payloads in ascending order.
  std::vector<std::string> probe_ids;
  for (int64_t seq = 1; seq <= session->client_sequence_number(); ++seq) {
    const browser_actuator::ActuatorUpstreamMessage* envelope =
        session->replay_buffer_for_testing().Find(seq);
    ASSERT_NE(envelope, nullptr);
    EXPECT_EQ(envelope->client_sequence_number(), seq);
    ASSERT_EQ(envelope->typed_payloads_size(), 1);
    browser_actuator::TransportProbe parsed;
    ASSERT_TRUE(parsed.ParseFromString(
        envelope->typed_payloads(0).proto_payload().value()));
    probe_ids.push_back(parsed.response().probe_id());
  }
  EXPECT_THAT(probe_ids, ElementsAre("seq1", "seq2", "seq3"));
}

TEST_F(ClientSessionStarterUpstreamReplayDisabledTest,
       DoesNotSeedReplayBufferWhenFeatureDisabled) {
  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  TransportSession* pending_session =
      starter()->StartClientSession("client_s1", PayloadType::kProbe,
                                    MakeProbe("seq1"), future.GetCallback());
  ASSERT_NE(pending_session, nullptr);
  ASSERT_TRUE(pending_session
                  ->SendUpstreamMessage(PayloadType::kProbe, MakeProbe("seq2"))
                  .has_value());

  test_url_loader_factory().AddResponse(kTestSendSessionMessageEndpoint, "OK",
                                        net::HTTP_OK);

  ASSERT_TRUE(future.Take().has_value());
  TransportSessionImpl* session =
      channel()->session_registry()->GetSessionImpl("client_s1");
  ASSERT_NE(session, nullptr);
  EXPECT_EQ(session->replay_buffer_for_testing().GetStats().buffered_entries,
            0u);
}

}  // namespace
}  // namespace stream_transport
