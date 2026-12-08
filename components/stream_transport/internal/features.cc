// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/stream_transport/internal/features.h"

namespace stream_transport {

BASE_FEATURE(kBrowserActuatorChannelEnabled, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kBrowserActuatorProtoStreamTransport,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kProtoStreamBaseReconnectionTime,
                   &kBrowserActuatorProtoStreamTransport,
                   base::Seconds(3));
BASE_FEATURE_PARAM(base::TimeDelta,
                   kProtoStreamMaxReconnectionTime,
                   &kBrowserActuatorProtoStreamTransport,
                   base::Minutes(5));

// TODO(crbug.com/534573786): Align the default with the production
// server's noop cadence once that is known.
BASE_FEATURE_PARAM(base::TimeDelta,
                   kProtoStreamStallTimeout,
                   &kBrowserActuatorProtoStreamTransport,
                   base::Minutes(2));

BASE_FEATURE_PARAM(int,
                   kMaxTransportSessions,
                   &kBrowserActuatorProtoStreamTransport,
                   10);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kTransportSessionIdleTimeout,
                   &kBrowserActuatorProtoStreamTransport,
                   base::Minutes(30));

BASE_FEATURE_PARAM(base::TimeDelta,
                   kBrowserActuatorUpstreamTimeout,
                   &kBrowserActuatorProtoStreamTransport,
                   base::Minutes(2));

BASE_FEATURE_PARAM(int,
                   kMaxPendingUpstreamRequests,
                   &kBrowserActuatorProtoStreamTransport,
                   64);

BASE_FEATURE(kBrowserActuatorUpstreamReplay, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(int,
                   kUpstreamReplayBufferMaxEntries,
                   &kBrowserActuatorUpstreamReplay,
                   64);

BASE_FEATURE_PARAM(int,
                   kUpstreamReplayBufferMaxBytes,
                   &kBrowserActuatorUpstreamReplay,
                   1024 * 1024);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kUpstreamReplayBufferMaxAge,
                   &kBrowserActuatorUpstreamReplay,
                   base::Hours(1));

}  // namespace stream_transport
