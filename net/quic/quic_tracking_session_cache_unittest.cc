// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/quic/quic_tracking_session_cache.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/strings/string_number_conversions.h"
#include "net/quic/quic_zero_rtt_no_ticket_reason.h"
#include "net/third_party/quiche/src/quiche/quic/core/crypto/transport_parameters.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_server_id.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/boringssl/src/include/openssl/ssl.h"

namespace net {
namespace {

constexpr size_t kMaxEntries = 16;
constexpr uint64_t kNowSeconds = 1'000'000;
constexpr uint32_t kTicketLifetimeSeconds = 3600;

struct LookupResult {
  bool found_ticket;
  std::optional<QuicZeroRttNoTicketReason> no_ticket_reason;
};

quic::QuicServerId ServerA() {
  return quic::QuicServerId("a.test", 443);
}

quic::QuicServerId ServerB() {
  return quic::QuicServerId("b.test", 443);
}

quic::QuicServerId NumberedServer(size_t number) {
  return quic::QuicServerId(base::NumberToString(number) + ".test", 443);
}

// Stores a ticket for `server_id` that is valid from `kNowSeconds` for
// `kTicketLifetimeSeconds`.
void InsertTicket(QuicTrackingSessionCache& cache,
                  const quic::QuicServerId& server_id) {
  bssl::UniquePtr<SSL_CTX> ssl_ctx(SSL_CTX_new(TLS_method()));
  ASSERT_TRUE(ssl_ctx);
  bssl::UniquePtr<SSL_SESSION> session(SSL_SESSION_new(ssl_ctx.get()));
  ASSERT_TRUE(session);
  SSL_SESSION_set_time(session.get(), kNowSeconds);
  SSL_SESSION_set_timeout(session.get(), kTicketLifetimeSeconds);
  cache.Insert(server_id, std::move(session), quic::TransportParameters(),
               /*application_state=*/nullptr);
}

LookupResult Lookup(QuicTrackingSessionCache& cache,
                    const quic::QuicServerId& server_id) {
  std::unique_ptr<quic::QuicResumptionState> state =
      cache.Lookup(server_id, quic::QuicWallTime::FromUNIXSeconds(kNowSeconds),
                   /*ctx=*/nullptr);
  return {.found_ticket = state != nullptr,
          .no_ticket_reason = cache.TakeNoTicketReasonForLastLookup(server_id)};
}

TEST(QuicTrackingSessionCacheTest, FirstLookupForServerIsColdStart) {
  QuicTrackingSessionCache::LookupHistory lookup_history;
  QuicTrackingSessionCache cache(kMaxEntries, lookup_history);

  LookupResult result_a = Lookup(cache, ServerA());
  EXPECT_FALSE(result_a.found_ticket);
  EXPECT_EQ(result_a.no_ticket_reason, QuicZeroRttNoTicketReason::kColdStart);

  LookupResult result_b = Lookup(cache, ServerB());
  EXPECT_FALSE(result_b.found_ticket);
  EXPECT_EQ(result_b.no_ticket_reason, QuicZeroRttNoTicketReason::kColdStart);
}

TEST(QuicTrackingSessionCacheTest, LaterLookupWithoutTicketIsOther) {
  QuicTrackingSessionCache::LookupHistory lookup_history;
  QuicTrackingSessionCache cache(kMaxEntries, lookup_history);
  Lookup(cache, ServerA());

  LookupResult result = Lookup(cache, ServerA());

  EXPECT_FALSE(result.found_ticket);
  EXPECT_EQ(result.no_ticket_reason, QuicZeroRttNoTicketReason::kOther);
}

TEST(QuicTrackingSessionCacheTest, ServerLookedUpInAnotherCacheIsOther) {
  QuicTrackingSessionCache::LookupHistory lookup_history;
  QuicTrackingSessionCache cache1(kMaxEntries, lookup_history);
  QuicTrackingSessionCache cache2(kMaxEntries, lookup_history);
  Lookup(cache1, ServerA());
  ASSERT_NO_FATAL_FAILURE(InsertTicket(cache1, ServerA()));

  LookupResult result = Lookup(cache2, ServerA());

  EXPECT_FALSE(result.found_ticket);
  EXPECT_EQ(result.no_ticket_reason, QuicZeroRttNoTicketReason::kOther);
}

TEST(QuicTrackingSessionCacheTest, CachesWithSeparateHistoryAreIndependent) {
  QuicTrackingSessionCache::LookupHistory lookup_history1;
  QuicTrackingSessionCache::LookupHistory lookup_history2;
  QuicTrackingSessionCache cache1(kMaxEntries, lookup_history1);
  QuicTrackingSessionCache cache2(kMaxEntries, lookup_history2);
  Lookup(cache1, ServerA());

  LookupResult result = Lookup(cache2, ServerA());

  EXPECT_FALSE(result.found_ticket);
  EXPECT_EQ(result.no_ticket_reason, QuicZeroRttNoTicketReason::kColdStart);
}

TEST(QuicTrackingSessionCacheTest, FoundTicketReportsOther) {
  QuicTrackingSessionCache::LookupHistory lookup_history;
  QuicTrackingSessionCache cache(kMaxEntries, lookup_history);
  ASSERT_NO_FATAL_FAILURE(InsertTicket(cache, ServerA()));

  LookupResult result = Lookup(cache, ServerA());

  EXPECT_TRUE(result.found_ticket);
  EXPECT_EQ(result.no_ticket_reason, QuicZeroRttNoTicketReason::kOther);
}

TEST(QuicTrackingSessionCacheTest, ReasonIsOnlyKnownForServerOfLastLookup) {
  QuicTrackingSessionCache::LookupHistory lookup_history;
  QuicTrackingSessionCache cache(kMaxEntries, lookup_history);
  EXPECT_EQ(cache.TakeNoTicketReasonForLastLookup(ServerA()), std::nullopt);

  cache.Lookup(ServerA(), quic::QuicWallTime::FromUNIXSeconds(kNowSeconds),
               /*ctx=*/nullptr);
  EXPECT_EQ(cache.TakeNoTicketReasonForLastLookup(ServerB()), std::nullopt);

  // The lookup was forgotten by the call above.
  EXPECT_EQ(cache.TakeNoTicketReasonForLastLookup(ServerA()), std::nullopt);
}

TEST(QuicTrackingSessionCacheTest, ReasonIsForgottenOnceTaken) {
  QuicTrackingSessionCache::LookupHistory lookup_history;
  QuicTrackingSessionCache cache(kMaxEntries, lookup_history);
  cache.Lookup(ServerA(), quic::QuicWallTime::FromUNIXSeconds(kNowSeconds),
               /*ctx=*/nullptr);

  EXPECT_EQ(cache.TakeNoTicketReasonForLastLookup(ServerA()),
            QuicZeroRttNoTicketReason::kColdStart);
  EXPECT_EQ(cache.TakeNoTicketReasonForLastLookup(ServerA()), std::nullopt);
}

TEST(QuicTrackingSessionCacheTest, LookupsBeyondHistoryLimitAreOther) {
  QuicTrackingSessionCache::LookupHistory lookup_history;
  QuicTrackingSessionCache cache(kMaxEntries, lookup_history);
  // Twice the limit, so that the history is full even if a few of the server
  // hashes collide.
  for (size_t i = 0; i < 2 * QuicTrackingSessionCache::kMaxTrackedServers;
       ++i) {
    Lookup(cache, NumberedServer(i));
  }

  // The history is full, so it is not known whether this is the first lookup
  // for the server.
  LookupResult result = Lookup(cache, ServerA());

  EXPECT_FALSE(result.found_ticket);
  EXPECT_EQ(result.no_ticket_reason, QuicZeroRttNoTicketReason::kOther);
}

}  // namespace
}  // namespace net
