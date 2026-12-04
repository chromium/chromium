// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_TRANSPORT_SESSION_UTIL_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_TRANSPORT_SESSION_UTIL_H_

#include <string_view>

#include "base/types/expected.h"

class Profile;

namespace glic {

// Error reasons returned by `WakeTransportSessionForGlic()`.
enum class WakeTransportSessionErrorReason {
  // `session_id` is empty, exceeds `kMaxSessionIdLength`, or contains
  // whitespace or non-printable ASCII characters.
  kInvalidArguments,
  // `profile` is ineligible, signed out, or `TransportService::WakeSession()`
  // failed.
  kExecutionFailed,
};

// Wakes a `stream_transport` session for `session_id` on `profile` via
// `TransportService::WakeSession()` attributed to `InitIngressSource::kGlic`.
// Returns `base::ok()` immediately if `session_id` is already active (leaving
// it untouched), or creates and starts the session. When experimental
// triggering is enabled for `profile`, also dispatches an empty
// `kExperimentalTriggering` wake payload (repeat pings on an existing session
// are deduplicated by `TransportSessionImpl::OnWakeMessage`).
base::expected<void, WakeTransportSessionErrorReason>
WakeTransportSessionForGlic(Profile* profile, std::string_view session_id);

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_TRANSPORT_SESSION_UTIL_H_
