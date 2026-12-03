// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/quic/quic_tracking_session_cache.h"

#include <stdint.h>

#include <optional>
#include <utility>

#include "base/hash/hash.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_server_id.h"

namespace net {

namespace {

uint32_t HashServerId(const quic::QuicServerId& server_id) {
  return static_cast<uint32_t>(base::FastHash(server_id.cache_key()));
}

}  // namespace

QuicTrackingSessionCache::LookupHistory::LookupHistory() = default;

QuicTrackingSessionCache::LookupHistory::~LookupHistory() = default;

bool QuicTrackingSessionCache::LookupHistory::RecordLookup(
    uint32_t server_hash) {
  if (looked_up_servers_.size() >= kMaxTrackedServers) {
    return false;
  }
  return looked_up_servers_.insert(server_hash).second;
}

QuicTrackingSessionCache::QuicTrackingSessionCache(
    size_t max_entries,
    LookupHistory& lookup_history)
    : quic::QuicClientSessionCache(max_entries),
      lookup_history_(lookup_history) {}

QuicTrackingSessionCache::~QuicTrackingSessionCache() = default;

std::unique_ptr<quic::QuicResumptionState> QuicTrackingSessionCache::Lookup(
    const quic::QuicServerId& server_id,
    quic::QuicWallTime now,
    const SSL_CTX* ctx) {
  std::unique_ptr<quic::QuicResumptionState> state =
      quic::QuicClientSessionCache::Lookup(server_id, now, ctx);

  const uint32_t server_hash = HashServerId(server_id);
  const bool is_first_lookup = lookup_history_->RecordLookup(server_hash);

  const QuicZeroRttNoTicketReason no_ticket_reason =
      !state && is_first_lookup ? QuicZeroRttNoTicketReason::kColdStart
                                : QuicZeroRttNoTicketReason::kOther;
  last_lookup_ = LookupRecord{.server_hash = server_hash,
                              .no_ticket_reason = no_ticket_reason};
  return state;
}

std::optional<QuicZeroRttNoTicketReason>
QuicTrackingSessionCache::TakeNoTicketReasonForLastLookup(
    const quic::QuicServerId& server_id) {
  const std::optional<LookupRecord> last_lookup =
      std::exchange(last_lookup_, std::nullopt);
  if (!last_lookup || last_lookup->server_hash != HashServerId(server_id)) {
    return std::nullopt;
  }
  return last_lookup->no_ticket_reason;
}

}  // namespace net
