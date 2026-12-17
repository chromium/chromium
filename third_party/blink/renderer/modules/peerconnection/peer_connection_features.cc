// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/peer_connection_features.h"

#include "base/feature_list.h"

namespace blink {

// Keep the metadata of RTC encoded frames after they are neutered.
// If disabled, the metadata is reset to default or no values.
BASE_FEATURE(kWebRtcEncodedTransformRememberMetadata,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Keep the type ("key" or "delta") of an RTCEncodedVideoFrame after it is
// neutered. If disabled, the type changes to "empty".
BASE_FEATURE(kWebRtcEncodedTransformRememberVideoFrameType,
             base::FEATURE_ENABLED_BY_DEFAULT);

// This feature enables encrypting RTP header extensions using RFC 6904, if
// requested. Requesting should be done using the RTP header extension API;
// doing it via SDP munging is possible, but not recommended.
BASE_FEATURE(kWebRtcEncryptedRtpHeaderExtensions,
             base::FEATURE_ENABLED_BY_DEFAULT);

// TODO(crbug.com/501209160): Re-enable after the standards-compliant
// behavior covers stats updates. See https://crbug.com/556516037
BASE_FEATURE(kWebRtcGenerateRemoteTrackIds, base::FEATURE_DISABLED_BY_DEFAULT);

// When setRemoteDescription(offer) is applied in "have-local-offer", an
// implicit rollback to "stable" happens before "have-remote-offer". If enabled,
// pendingRemoteDescription is kept null while the injected "stable"
// signalingstatechange event is fired, as required by the spec.
// Kill switch.
// TODO(crbug.com/488071544): Remove after the new behavior has been stable on
// the Stable channel for a few milestones without regressions.
BASE_FEATURE(kWebRtcImplicitRollbackClearsPendingRemoteDescription,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, an operation on the RTCPeerConnection operations chain is
// considered to be on the chain until its promise (or callback) has settled on
// the main thread, not just until the signaling thread has finished processing
// it. In particular, createOffer() and createAnswer() only report failures
// synchronously (i.e., on the same task) when there are no unsettled chained
// operations, as required by the spec.
// Kill switch.
// TODO(crbug.com/488071544): Remove after the new behavior has been stable on
// the Stable channel for a few milestones without regressions.
BASE_FEATURE(kWebRtcOperationsChainTracksUnsettledPromises,
             base::FEATURE_ENABLED_BY_DEFAULT);

// The adapter of an RTCIceTransport can be initialized after the native
// transport has started its connectivity checks, or has connected. If enabled,
// the adapter then reports the states that the transport has passed through,
// and its selected candidate pair, so that script still sees "checking" before
// "connected". If disabled, the RTCIceTransport stays "new" until the next
// state change of the native transport.
// Kill switch.
// TODO(crbug.com/443019066): Remove after the new behavior has been stable on
// the Stable channel for a few milestones without regressions.
BASE_FEATURE(kWebRtcReplayMissedIceTransportStates,
             base::FEATURE_ENABLED_BY_DEFAULT);

// This features enables the restriction that frames sent to an
// RTCRtpScriptTransformer's writable must come from the transformer's readable
// and must be written in the same order in which they are read. This feature
// does not affect streams created with the createEncodedStreams() method, which
// never applies this restriction.
BASE_FEATURE(kWebRtcRtpScriptTransformerFrameRestrictions,
             base::FEATURE_ENABLED_BY_DEFAULT);

}  // namespace blink
