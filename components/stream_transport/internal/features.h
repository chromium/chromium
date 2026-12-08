// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_STREAM_TRANSPORT_INTERNAL_FEATURES_H_
#define COMPONENTS_STREAM_TRANSPORT_INTERNAL_FEATURES_H_

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"

namespace stream_transport {

// Features and params of the transport: kill switches and tuning knobs.
// The endpoints are not here; the embedder passes them in through
// `TransportServiceConfig`.

// Controls whether the background transport channel is enabled. If disabled,
// no connection will be made.
BASE_DECLARE_FEATURE(kBrowserActuatorChannelEnabled);

// The server→client push transport backed by the Rust StreamBody framing
// parser. On by default; serves as a kill switch and as the anchor for
// the transport tuning params below.
BASE_DECLARE_FEATURE(kBrowserActuatorProtoStreamTransport);

// Reconnection backoff: the first retry waits the base time, and each
// further consecutive failure doubles the wait, up to the max.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kProtoStreamBaseReconnectionTime);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kProtoStreamMaxReconnectionTime);

// How long a connected stream may stay byteless before the stall watchdog
// declares it dead and reconnects; the server is expected to emit periodic
// `noop` keep-alives. Zero disables the watchdog entirely.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kProtoStreamStallTimeout);

// Maximum number of concurrent active transport sessions.
BASE_DECLARE_FEATURE_PARAM(int, kMaxTransportSessions);

// Idle timeout after which an inactive transport session may be evicted when
// creating a new session. Zero disables idle eviction.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kTransportSessionIdleTimeout);

// Timeout for an upstream `SendSessionMessage` HTTP POST request.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kBrowserActuatorUpstreamTimeout);

// Maximum number of concurrent in-flight upstream HTTP POST requests.
BASE_DECLARE_FEATURE_PARAM(int, kMaxPendingUpstreamRequests);

// Controls whether each transport session retains a bounded in-memory replay
// buffer of recent upstream envelopes so the server can request resends after
// recovery. On by default; serves as a kill switch and as the anchor for the
// replay buffer tuning params below.
BASE_DECLARE_FEATURE(kBrowserActuatorUpstreamReplay);

// Maximum number of upstream envelopes kept per session in
// `UpstreamReplayBuffer`.
BASE_DECLARE_FEATURE_PARAM(int, kUpstreamReplayBufferMaxEntries);

// Maximum total serialized byte size of upstream envelopes kept per session in
// `UpstreamReplayBuffer`.
BASE_DECLARE_FEATURE_PARAM(int, kUpstreamReplayBufferMaxBytes);

// Maximum age of a buffered upstream envelope in `UpstreamReplayBuffer`.
// Non-positive values disable retention (fail closed).
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kUpstreamReplayBufferMaxAge);
}  // namespace stream_transport

#endif  // COMPONENTS_STREAM_TRANSPORT_INTERNAL_FEATURES_H_
