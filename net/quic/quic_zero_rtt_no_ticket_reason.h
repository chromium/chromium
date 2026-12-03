// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_QUIC_QUIC_ZERO_RTT_NO_TICKET_REASON_H_
#define NET_QUIC_QUIC_ZERO_RTT_NO_TICKET_REASON_H_

namespace net {

// Why a QUIC handshake had no TLS session ticket to offer, which rules out
// 0-RTT. See `QuicTrackingSessionCache` for how the reason is determined.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(QuicZeroRttNoTicketReason)
enum class QuicZeroRttNoTicketReason {
  // Anything else. For example, a ticket was looked up for this server before,
  // or the session cache had a ticket that the TLS stack then did not offer.
  kOther = 0,
  // No ticket had been looked up for this server before, in any of the
  // QuicSessionPool's session caches. This also covers servers that the client
  // never connected to.
  kColdStart = 1,
  kMaxValue = kColdStart,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/net/enums.xml:QuicZeroRttNoTicketReason)

}  // namespace net

#endif  // NET_QUIC_QUIC_ZERO_RTT_NO_TICKET_REASON_H_
