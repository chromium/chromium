// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_TRANSPORT_SESSION_UTIL_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_TRANSPORT_SESSION_UTIL_H_

#include <string_view>

class Profile;

namespace glic {

// Returns whether waking a `stream_transport` session is enabled for
// `profile` (requires a regular profile whose `GlicProviderSpec` supports
// `GlicFeature::kWakeTransportSession`).
bool CanWakeTransportSessionForGlic(Profile& profile);

// Wakes a `stream_transport` session for `session_id` on `profile` via
// `TransportService::WakeSession()` attributed to `InitIngressSource::kGlic`.
// Returns `true` immediately if `session_id` is already active (leaving it
// untouched), or creates and starts the session. Returns `false` if waking is
// disabled for `profile`, the profile is signed out, or
// `TransportService::WakeSession()` fails. When experimental triggering is
// enabled for `profile`, also dispatches an empty `kExperimentalTriggering`
// wake payload (repeat pings on an existing session are deduplicated by
// `TransportSessionImpl::OnWakeMessage`).
bool WakeTransportSessionForGlic(Profile& profile, std::string_view session_id);

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_TRANSPORT_SESSION_UTIL_H_
