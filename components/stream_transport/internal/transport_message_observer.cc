// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/stream_transport/internal/transport_message_observer.h"

namespace stream_transport {

void TransportMessageObserver::OnClientSessionStartGraduated(
    std::string_view session_id) {}

void TransportMessageObserver::OnClientSessionStartAborted(
    std::string_view session_id) {}

}  // namespace stream_transport
