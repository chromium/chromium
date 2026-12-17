// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/adapters/ice_transport_adapter_impl.h"

#include <memory>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/modules/peerconnection/adapters/ice_transport_adapter.h"
#include "third_party/blink/renderer/modules/peerconnection/peer_connection_features.h"
#include "third_party/webrtc/api/candidate.h"
#include "third_party/webrtc/api/ice_transport_interface.h"
#include "third_party/webrtc/api/make_ref_counted.h"
#include "third_party/webrtc/api/scoped_refptr.h"
#include "third_party/webrtc/api/transport/enums.h"
#include "third_party/webrtc/p2p/base/candidate_pair_interface.h"
#include "third_party/webrtc/p2p/base/ice_transport_internal.h"
#include "third_party/webrtc/p2p/test/mock_ice_transport.h"
#include "third_party/webrtc/rtc_base/socket_address.h"

namespace blink {

namespace {

using testing::Eq;
using testing::InSequence;
using testing::NiceMock;
using testing::Pair;
using testing::Property;
using testing::Return;
using testing::StrictMock;
using webrtc::IceTransportState;

class MockDelegate : public IceTransportAdapter::Delegate {
 public:
  MOCK_METHOD(void,
              OnGatheringStateChanged,
              (webrtc::IceGatheringState),
              (override));
  MOCK_METHOD(void, OnStateChanged, (IceTransportState), (override));
  MOCK_METHOD(void,
              OnSelectedCandidatePairChanged,
              ((const std::pair<webrtc::Candidate, webrtc::Candidate>&)),
              (override));
};

// Hands out an IceTransportInternal that is owned by the test.
class FakeIceTransport : public webrtc::IceTransportInterface {
 public:
  explicit FakeIceTransport(webrtc::IceTransportInternal* internal)
      : internal_(internal) {}

  webrtc::IceTransportInternal* internal() override { return internal_; }

 private:
  const raw_ptr<webrtc::IceTransportInternal> internal_;
};

class IceTransportAdapterImplTest : public testing::Test {
 protected:
  IceTransportAdapterImplTest() {
    ON_CALL(native_transport_, gathering_state())
        .WillByDefault(Return(webrtc::kIceGatheringNew));
    SetNativeState(IceTransportState::kNew);
  }

  void SetNativeState(IceTransportState state) {
    ON_CALL(native_transport_, GetIceTransportState())
        .WillByDefault(Return(state));
  }

  // The adapter is created when the transport is surfaced to script, which
  // can be after the native transport has started to make progress.
  std::unique_ptr<IceTransportAdapterImpl> CreateAdapter() {
    return std::make_unique<IceTransportAdapterImpl>(
        &delegate_,
        webrtc::make_ref_counted<FakeIceTransport>(&native_transport_));
  }

  NiceMock<webrtc::MockIceTransport> native_transport_;
  StrictMock<MockDelegate> delegate_;
};

TEST_F(IceTransportAdapterImplTest, NewTransportReportsNoState) {
  std::unique_ptr<IceTransportAdapterImpl> adapter = CreateAdapter();
}

TEST_F(IceTransportAdapterImplTest, ReportsStateOfCheckingTransport) {
  SetNativeState(IceTransportState::kChecking);

  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kChecking));
  std::unique_ptr<IceTransportAdapterImpl> adapter = CreateAdapter();
}

TEST_F(IceTransportAdapterImplTest, ReportsCheckingBeforeConnected) {
  SetNativeState(IceTransportState::kConnected);

  InSequence sequence;
  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kChecking));
  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kConnected));
  std::unique_ptr<IceTransportAdapterImpl> adapter = CreateAdapter();
}

TEST_F(IceTransportAdapterImplTest,
       ReportsCheckingAndConnectedBeforeCompleted) {
  SetNativeState(IceTransportState::kCompleted);

  InSequence sequence;
  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kChecking));
  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kConnected));
  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kCompleted));
  std::unique_ptr<IceTransportAdapterImpl> adapter = CreateAdapter();
}

// A transport is only disconnected after it has been connected.
TEST_F(IceTransportAdapterImplTest,
       ReportsCheckingAndConnectedBeforeDisconnected) {
  SetNativeState(IceTransportState::kDisconnected);

  InSequence sequence;
  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kChecking));
  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kConnected));
  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kDisconnected));
  std::unique_ptr<IceTransportAdapterImpl> adapter = CreateAdapter();
}

// A transport only fails after it has had connections to check.
TEST_F(IceTransportAdapterImplTest, ReportsCheckingBeforeFailed) {
  SetNativeState(IceTransportState::kFailed);

  InSequence sequence;
  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kChecking));
  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kFailed));
  std::unique_ptr<IceTransportAdapterImpl> adapter = CreateAdapter();
}

TEST_F(IceTransportAdapterImplTest, ReportsStateOfClosedTransport) {
  SetNativeState(IceTransportState::kClosed);

  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kClosed));
  std::unique_ptr<IceTransportAdapterImpl> adapter = CreateAdapter();
}

// The native transport selects a candidate pair before it reports that it is
// connected.
TEST_F(IceTransportAdapterImplTest,
       ReportsSelectedCandidatePairBeforeConnected) {
  const webrtc::SocketAddress local_address("192.0.2.1", 1000);
  const webrtc::SocketAddress remote_address("192.0.2.2", 2000);
  webrtc::CandidatePair selected_pair;
  selected_pair.local.set_address(local_address);
  selected_pair.remote.set_address(remote_address);
  ON_CALL(native_transport_, GetSelectedCandidatePair())
      .WillByDefault(Return(selected_pair));
  SetNativeState(IceTransportState::kConnected);

  InSequence sequence;
  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kChecking));
  EXPECT_CALL(delegate_,
              OnSelectedCandidatePairChanged(Pair(
                  Property(&webrtc::Candidate::address, Eq(local_address)),
                  Property(&webrtc::Candidate::address, Eq(remote_address)))));
  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kConnected));
  std::unique_ptr<IceTransportAdapterImpl> adapter = CreateAdapter();
}

TEST_F(IceTransportAdapterImplTest, ReportsLaterStateChanges) {
  SetNativeState(IceTransportState::kChecking);
  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kChecking));
  std::unique_ptr<IceTransportAdapterImpl> adapter = CreateAdapter();
  testing::Mock::VerifyAndClearExpectations(&delegate_);

  SetNativeState(IceTransportState::kConnected);
  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kConnected));
  native_transport_.NotifyIceTransportStateChanged(&native_transport_);
}

// With the kill switch off, the adapter only reports what the native transport
// does after the adapter was created, as it used to.
TEST_F(IceTransportAdapterImplTest, ReportsNoMissedStateIfReplayIsDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kWebRtcReplayMissedIceTransportStates);
  ON_CALL(native_transport_, GetSelectedCandidatePair())
      .WillByDefault(Return(webrtc::CandidatePair()));
  SetNativeState(IceTransportState::kConnected);

  // `delegate_` is a strict mock, so any report here fails the test.
  std::unique_ptr<IceTransportAdapterImpl> adapter = CreateAdapter();

  SetNativeState(IceTransportState::kCompleted);
  EXPECT_CALL(delegate_, OnStateChanged(IceTransportState::kCompleted));
  native_transport_.NotifyIceTransportStateChanged(&native_transport_);
}

}  // namespace

}  // namespace blink
