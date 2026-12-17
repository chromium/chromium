// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_ADAPTERS_ICE_TRANSPORT_ADAPTER_IMPL_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_ADAPTERS_ICE_TRANSPORT_ADAPTER_IMPL_H_

#include <optional>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/modules/peerconnection/adapters/ice_transport_adapter.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/webrtc/api/candidate.h"
#include "third_party/webrtc/api/ice_transport_interface.h"
#include "third_party/webrtc/api/scoped_refptr.h"
#include "third_party/webrtc/p2p/base/port.h"
#include "third_party/webrtc/p2p/base/port_allocator.h"
#include "third_party/webrtc/p2p/base/transport_description.h"
#include "third_party/webrtc/rtc_base/network_route.h"

namespace blink {

// IceTransportAdapter implementation backed by the WebRTC PortAllocator /
// P2PTransportChannel.
class MODULES_EXPORT IceTransportAdapterImpl final
    : public IceTransportAdapter {
 public:
  // Create an IceTransportAdapter for an existing |ice_transport_channel|
  // object.
  IceTransportAdapterImpl(Delegate* delegate,
                          webrtc::scoped_refptr<webrtc::IceTransportInterface>
                              ice_transport_channel);

  ~IceTransportAdapterImpl() override;

  // IceTransportAdapter overrides.
  void StartGathering(
      const webrtc::IceParameters& local_parameters,
      const webrtc::ServerAddresses& stun_servers,
      const std::vector<webrtc::RelayServerConfig>& turn_servers,
      IceTransportPolicy policy) override;
  void Start(
      const webrtc::IceParameters& remote_parameters,
      webrtc::IceRole role,
      const Vector<webrtc::Candidate>& initial_remote_candidates) override;
  void HandleRemoteRestart(
      const webrtc::IceParameters& new_remote_parameters) override;
  void AddRemoteCandidate(const webrtc::Candidate& candidate) override;

 private:
  webrtc::IceTransportInternal* ice_transport_channel() {
    return ice_transport_channel_->internal();
  }
  void SetupIceTransportChannel();

  // Reports what the native transport has done before this adapter subscribed
  // to its state changes.
  void ReplayMissedStateChanges();

  // Reports the selected candidate pair of the native transport, if it has one.
  void ReportSelectedCandidatePair();

  // Callbacks from P2PTransportChannel.
  void OnGatheringStateChanged(webrtc::IceTransportInternal* transport);
  void OnCandidateGathered(webrtc::IceTransportInternal* transport,
                           const webrtc::Candidate& candidate);
  void OnStateChanged(webrtc::IceTransportInternal* transport);
  void OnNetworkRouteChanged(
      std::optional<webrtc::NetworkRoute> new_network_route);
  void OnRoleConflict(webrtc::IceTransportInternal* transport);

  const raw_ptr<Delegate> delegate_;
  webrtc::scoped_refptr<webrtc::IceTransportInterface> ice_transport_channel_;
  base::WeakPtrFactory<IceTransportAdapterImpl> weak_factory_{this};
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_ADAPTERS_ICE_TRANSPORT_ADAPTER_IMPL_H_
