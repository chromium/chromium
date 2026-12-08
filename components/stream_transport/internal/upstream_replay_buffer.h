// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_STREAM_TRANSPORT_INTERNAL_UPSTREAM_REPLAY_BUFFER_H_
#define COMPONENTS_STREAM_TRANSPORT_INTERNAL_UPSTREAM_REPLAY_BUFFER_H_

#include <cstddef>
#include <cstdint>

#include "base/containers/circular_deque.h"
#include "base/memory/raw_ref.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/time/default_tick_clock.h"
#include "base/time/tick_clock.h"
#include "base/time/time.h"
#include "components/stream_transport/internal/proto/transport_messages.pb.h"

namespace stream_transport {

enum class UpstreamReplayEvictionReason;

// Bounded, per-session in-memory replay buffer of sent
// `ActuatorUpstreamMessage` envelopes. Owned by `TransportSessionImpl` so
// buffered plaintext never outlives the session, and bound to the session's UI
// sequence.
//
// Invariants: entries are sorted by `client_sequence_number`; entry and byte
// caps hold after every `Add()`; age expiration is evaluated lazily on buffer
// operations (no timer).
class UpstreamReplayBuffer {
 public:
  struct Config {
    static Config FromFeatureParams();

    size_t max_entries = 64;
    size_t max_bytes = 1024 * 1024;
    // Non-positive values disable retention (fail closed).
    base::TimeDelta max_age = base::Hours(1);
  };

  struct Stats {
    size_t buffered_entries = 0;
    size_t buffered_bytes = 0;
    // `0` when `buffered_entries == 0` (valid sequence numbers are positive).
    int64_t oldest_sequence_number = 0;
    int64_t newest_sequence_number = 0;
    size_t evicted_entries = 0;
  };

  // `clock` must be non-null and must outlive this `UpstreamReplayBuffer`.
  explicit UpstreamReplayBuffer(
      Config config = Config::FromFeatureParams(),
      const base::TickClock* clock = base::DefaultTickClock::GetInstance());
  ~UpstreamReplayBuffer();

  UpstreamReplayBuffer(const UpstreamReplayBuffer&) = delete;
  UpstreamReplayBuffer& operator=(const UpstreamReplayBuffer&) = delete;

  // Prunes expired entries and inserts or replaces `envelope`, evicting the
  // oldest entries to hold the count and byte caps. Ignores non-positive seqs.
  void Add(const browser_actuator::ActuatorUpstreamMessage& envelope);

  // TODO(crbug.com/592777510): Show these stats per session in
  // chrome://browser-actuator-internals.
  Stats GetStats() const;

 private:
  struct Entry {
    Entry(browser_actuator::ActuatorUpstreamMessage envelope,
          size_t byte_size,
          base::TimeTicks added_at);
    Entry(Entry&&) noexcept;
    Entry& operator=(Entry&&) noexcept;
    ~Entry();

    browser_actuator::ActuatorUpstreamMessage envelope;
    size_t byte_size = 0;
    base::TimeTicks added_at;
  };

  void EvictFront(UpstreamReplayEvictionReason reason)
      VALID_CONTEXT_REQUIRED(sequence_checker_);

  void EvictExpired(base::TimeTicks now)
      VALID_CONTEXT_REQUIRED(sequence_checker_);

  SEQUENCE_CHECKER(sequence_checker_);

  const Config config_;
  const raw_ref<const base::TickClock> clock_;
  base::circular_deque<Entry> entries_ GUARDED_BY_CONTEXT(sequence_checker_);
  size_t total_bytes_ GUARDED_BY_CONTEXT(sequence_checker_) = 0;
  size_t evicted_entries_ GUARDED_BY_CONTEXT(sequence_checker_) = 0;
};

}  // namespace stream_transport

#endif  // COMPONENTS_STREAM_TRANSPORT_INTERNAL_UPSTREAM_REPLAY_BUFFER_H_
