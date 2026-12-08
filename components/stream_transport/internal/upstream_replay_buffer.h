// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_STREAM_TRANSPORT_INTERNAL_UPSTREAM_REPLAY_BUFFER_H_
#define COMPONENTS_STREAM_TRANSPORT_INTERNAL_UPSTREAM_REPLAY_BUFFER_H_

#include <cstddef>
#include <cstdint>
#include <optional>

#include "base/containers/circular_deque.h"
#include "base/containers/flat_set.h"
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
    int64_t acked_through_sequence_number = 0;
    size_t evicted_entries = 0;
  };

  static constexpr size_t kMaxTrackedOversizedSequences = 64;
  static constexpr size_t kMaxSequencesPerLookup = 256;

  // Bounded inclusive window resolved by `RequestedWindow()`.
  // Default-constructs empty (`first > last`, `Size() == 0`). When
  // `max_sequences == 0`, `first > last`, `Size() == 0`, and `truncated`.
  struct SequenceWindow {
    int64_t first = 1;
    int64_t last = 0;
    bool truncated = false;

    size_t Size() const;
  };

  // Computes `[from, min(max_sent, from + max_sequences - 1)]`, or `nullopt`
  // when `from <= 0` or `from > max_sent`.
  static std::optional<SequenceWindow> RequestedWindow(
      int64_t from_sequence_number,
      int64_t max_sent_sequence_number,
      size_t max_sequences = kMaxSequencesPerLookup);

  // `clock` must be non-null and must outlive this `UpstreamReplayBuffer`.
  explicit UpstreamReplayBuffer(
      Config config = Config::FromFeatureParams(),
      const base::TickClock* clock = base::DefaultTickClock::GetInstance());
  ~UpstreamReplayBuffer();

  UpstreamReplayBuffer(const UpstreamReplayBuffer&) = delete;
  UpstreamReplayBuffer& operator=(const UpstreamReplayBuffer&) = delete;

  // Prunes expired entries and inserts or replaces `envelope`, evicting the
  // oldest entries to hold the count and byte caps. Ignores non-positive seqs
  // and seqs at or below the ack watermark.
  void Add(const browser_actuator::ActuatorUpstreamMessage& envelope);

  // Prunes expired entries from the buffer using the current clock reading.
  void PruneExpired();

  // Returns true if `sequence_number` is currently present in the buffer
  // without pruning expired entries or copying the envelope. Call
  // `PruneExpired()` first when checking a window against `config_.max_age`.
  bool Contains(int64_t sequence_number) const;

  // Returns a non-owning pointer to the buffered envelope for
  // `sequence_number`, or `nullptr` if absent, without pruning expired entries.
  // Call `PruneExpired()` first when enforcing `config_.max_age`. The returned
  // pointer is invalidated by any subsequent mutating call on the buffer.
  const browser_actuator::ActuatorUpstreamMessage* Find(
      int64_t sequence_number) const;

  // Drops buffered entries with `client_sequence_number <= sequence_number` and
  // advances the ack watermark monotonically; ignores values <= current.
  void AckThrough(int64_t sequence_number);

  // Best-effort reason a missing `sequence_number` is absent:
  // `REASON_OVERSIZED` if tracked as oversized, `REASON_EVICTED` if `<=
  // max_evicted_sequence_number_`, otherwise `REASON_NOT_BUFFERED`.
  browser_actuator::ControlCommand::UpstreamUnavailable::Reason ClassifyMissing(
      int64_t sequence_number) const;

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

  const Entry* FindEntry(int64_t sequence_number) const
      VALID_CONTEXT_REQUIRED(sequence_checker_);

  void EvictFront(UpstreamReplayEvictionReason reason)
      VALID_CONTEXT_REQUIRED(sequence_checker_);

  void EvictExpired(base::TimeTicks now)
      VALID_CONTEXT_REQUIRED(sequence_checker_);

  SEQUENCE_CHECKER(sequence_checker_);

  const Config config_;
  const raw_ref<const base::TickClock> clock_;
  base::circular_deque<Entry> entries_ GUARDED_BY_CONTEXT(sequence_checker_);
  size_t total_bytes_ GUARDED_BY_CONTEXT(sequence_checker_) = 0;
  // Highest `client_sequence_number` acknowledged via `AckThrough()`, or 0 if
  // none have been acknowledged yet. Advances monotonically; no entry in
  // `entries_` or `oversized_sequences_` has a sequence number
  // `<= acked_through_sequence_number_`.
  int64_t acked_through_sequence_number_ GUARDED_BY_CONTEXT(sequence_checker_) =
      0;
  size_t evicted_entries_ GUARDED_BY_CONTEXT(sequence_checker_) = 0;
  // Highest `client_sequence_number` evicted due to count/byte/age caps, or 0
  // if none have been evicted yet.
  int64_t max_evicted_sequence_number_ GUARDED_BY_CONTEXT(sequence_checker_) =
      0;
  // Bounded set of sequence numbers skipped on `Add()` because their
  // serialized size exceeded `config_.max_bytes`.
  base::flat_set<int64_t> oversized_sequences_
      GUARDED_BY_CONTEXT(sequence_checker_);
};

}  // namespace stream_transport

#endif  // COMPONENTS_STREAM_TRANSPORT_INTERNAL_UPSTREAM_REPLAY_BUFFER_H_
