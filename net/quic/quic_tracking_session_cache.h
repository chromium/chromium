// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_QUIC_QUIC_TRACKING_SESSION_CACHE_H_
#define NET_QUIC_QUIC_TRACKING_SESSION_CACHE_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>

#include "base/memory/raw_ref.h"
#include "net/base/net_export.h"
#include "net/quic/quic_zero_rtt_no_ticket_reason.h"
#include "net/third_party/quiche/src/quiche/quic/core/crypto/quic_client_session_cache.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_time.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/boringssl/src/include/openssl/base.h"

namespace net {

// A quic::QuicClientSessionCache that also keeps enough history to explain,
// for metrics, why a lookup found no TLS session ticket.
//
// For now it only tells the first lookup for a server from later ones.
//
// This class only exists for Net.QuicSession.ZeroRttNoTicketReason. Remove it
// with that histogram.
//
// Servers are remembered by a 32-bit hash of their quic::QuicServerId to keep
// the cost per server small and the collision rate the same on 32-bit and
// 64-bit platforms. A hash collision can only skew metrics.
class NET_EXPORT_PRIVATE QuicTrackingSessionCache final
    : public quic::QuicClientSessionCache {
 public:
  // Limit on the number of servers that a LookupHistory remembers. Lookups for
  // servers seen after that are reported as kOther.
  static constexpr size_t kMaxTrackedServers = 4096;

  // Remembers which servers had a ticket looked up in any of the session
  // caches of a QuicSessionPool.
  class NET_EXPORT_PRIVATE LookupHistory {
   public:
    LookupHistory();
    LookupHistory(const LookupHistory&) = delete;
    LookupHistory& operator=(const LookupHistory&) = delete;
    ~LookupHistory();

    // Records a lookup for the server with hash `server_hash`. Returns true if
    // it is the first one. Returns false if the history is full, since it is
    // then not known whether the server was looked up before.
    bool RecordLookup(uint32_t server_hash);

   private:
    absl::flat_hash_set<uint32_t> looked_up_servers_;
  };

  // `lookup_history` must outlive this object.
  QuicTrackingSessionCache(size_t max_entries, LookupHistory& lookup_history);

  QuicTrackingSessionCache(const QuicTrackingSessionCache&) = delete;
  QuicTrackingSessionCache& operator=(const QuicTrackingSessionCache&) = delete;

  ~QuicTrackingSessionCache() override;

  // quic::QuicClientSessionCache:
  std::unique_ptr<quic::QuicResumptionState> Lookup(
      const quic::QuicServerId& server_id,
      quic::QuicWallTime now,
      const SSL_CTX* ctx) override;

  // Returns the reason to report if the handshake that made the most recent
  // Lookup() ends up offering no ticket, and forgets that lookup. Call it
  // right after the lookup, before another handshake uses this object.
  //
  // If the lookup found a ticket, the reason is `kOther`, because the TLS
  // stack can still decline to offer a ticket that it considers unusable.
  // Returns nullopt if there was no Lookup() since the last call, or if it was
  // not for `server_id`.
  std::optional<QuicZeroRttNoTicketReason> TakeNoTicketReasonForLastLookup(
      const quic::QuicServerId& server_id);

 private:
  // The server and the outcome of a Lookup().
  struct LookupRecord {
    uint32_t server_hash;
    QuicZeroRttNoTicketReason no_ticket_reason;
  };

  const raw_ref<LookupHistory> lookup_history_;

  // The most recent Lookup(), until TakeNoTicketReasonForLastLookup() is
  // called.
  std::optional<LookupRecord> last_lookup_;
};

}  // namespace net

#endif  // NET_QUIC_QUIC_TRACKING_SESSION_CACHE_H_
