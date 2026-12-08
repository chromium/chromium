// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/stream_transport/internal/upstream_replay_buffer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/numerics/checked_math.h"
#include "base/numerics/safe_conversions.h"
#include "base/sequence_checker.h"
#include "base/time/tick_clock.h"
#include "base/time/time.h"
#include "components/stream_transport/internal/features.h"
#include "components/stream_transport/internal/metrics_utils.h"
#include "components/stream_transport/internal/proto/transport_messages.pb.h"

namespace stream_transport {

// static
UpstreamReplayBuffer::Config UpstreamReplayBuffer::Config::FromFeatureParams() {
  return {
      .max_entries =
          base::saturated_cast<size_t>(kUpstreamReplayBufferMaxEntries.Get()),
      .max_bytes =
          base::saturated_cast<size_t>(kUpstreamReplayBufferMaxBytes.Get()),
      .max_age = std::max(base::TimeDelta(), kUpstreamReplayBufferMaxAge.Get()),
  };
}

size_t UpstreamReplayBuffer::SequenceWindow::Size() const {
  if (last < first) {
    return 0u;
  }
  return base::CheckAdd(base::CheckSub(last, first).Cast<size_t>(), size_t{1})
      .ValueOrDie();
}

UpstreamReplayBuffer::Entry::Entry(
    browser_actuator::ActuatorUpstreamMessage envelope,
    size_t byte_size,
    base::TimeTicks added_at)
    : envelope(std::move(envelope)), byte_size(byte_size), added_at(added_at) {}

UpstreamReplayBuffer::Entry::Entry(Entry&&) noexcept = default;
UpstreamReplayBuffer::Entry& UpstreamReplayBuffer::Entry::operator=(
    Entry&&) noexcept = default;
UpstreamReplayBuffer::Entry::~Entry() = default;

UpstreamReplayBuffer::UpstreamReplayBuffer(Config config,
                                           const base::TickClock* clock)
    : config_(config), clock_(CHECK_DEREF(clock)) {}

UpstreamReplayBuffer::~UpstreamReplayBuffer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void UpstreamReplayBuffer::Add(
    const browser_actuator::ActuatorUpstreamMessage& envelope) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const int64_t seq = envelope.client_sequence_number();
  if (seq <= 0 || seq <= acked_through_sequence_number_) {
    return;
  }

  const base::TimeTicks now = clock_->NowTicks();
  EvictExpired(now);

  const size_t entry_bytes = envelope.ByteSizeLong();
  std::optional<UpstreamReplayEvictionReason> reject_reason;
  if (entry_bytes > config_.max_bytes) {
    oversized_sequences_.insert(seq);
    if (oversized_sequences_.size() > kMaxTrackedOversizedSequences) {
      oversized_sequences_.erase(oversized_sequences_.begin());
    }
    reject_reason = UpstreamReplayEvictionReason::kOversized;
  } else if (config_.max_entries == 0) {
    max_evicted_sequence_number_ = std::max(max_evicted_sequence_number_, seq);
    reject_reason = UpstreamReplayEvictionReason::kCountCap;
  } else if (!config_.max_age.is_positive()) {
    max_evicted_sequence_number_ = std::max(max_evicted_sequence_number_, seq);
    reject_reason = UpstreamReplayEvictionReason::kAge;
  }
  if (reject_reason.has_value()) {
    ++evicted_entries_;
    RecordUpstreamReplayEviction(*reject_reason);
    RecordUpstreamReplayBufferSize(entries_.size(), total_bytes_);
    return;
  }

  Entry new_entry{envelope, entry_bytes, now};
  if (entries_.empty() ||
      seq > entries_.back().envelope.client_sequence_number()) {
    entries_.push_back(std::move(new_entry));
  } else {
    auto insert_it = std::lower_bound(
        entries_.begin(), entries_.end(), seq,
        [](const Entry& entry, int64_t target_seq) {
          return entry.envelope.client_sequence_number() < target_seq;
        });
    if (insert_it != entries_.end() &&
        insert_it->envelope.client_sequence_number() == seq) {
      CHECK_GE(total_bytes_, insert_it->byte_size);
      total_bytes_ -= insert_it->byte_size;
      *insert_it = std::move(new_entry);
    } else {
      entries_.insert(insert_it, std::move(new_entry));
    }
  }
  total_bytes_ += entry_bytes;

  while (entries_.size() > config_.max_entries) {
    EvictFront(UpstreamReplayEvictionReason::kCountCap);
  }
  while (total_bytes_ > config_.max_bytes) {
    EvictFront(UpstreamReplayEvictionReason::kByteCap);
  }

  CHECK_LE(entries_.size(), config_.max_entries);
  CHECK_LE(total_bytes_, config_.max_bytes);
  RecordUpstreamReplayBufferSize(entries_.size(), total_bytes_);

  oversized_sequences_.erase(seq);
}

// static
std::optional<UpstreamReplayBuffer::SequenceWindow>
UpstreamReplayBuffer::RequestedWindow(int64_t from_sequence_number,
                                      int64_t max_sent_sequence_number,
                                      size_t max_sequences) {
  if (from_sequence_number <= 0 ||
      from_sequence_number > max_sent_sequence_number) {
    return std::nullopt;
  }

  // `1 <= from_sequence_number <= max_sent_sequence_number <= INT64_MAX`, so
  // `max_sent_sequence_number - from_sequence_number` is in `[0, INT64_MAX -
  // 1]` and cannot overflow.
  const uint64_t available =
      base::CheckAdd(
          base::CheckSub(max_sent_sequence_number, from_sequence_number)
              .Cast<uint64_t>(),
          uint64_t{1})
          .ValueOrDie();
  const bool truncated = available > max_sequences;
  const uint64_t count = truncated ? uint64_t{max_sequences} : available;
  if (count == 0) {
    return SequenceWindow{
        .first = from_sequence_number,
        .last = from_sequence_number - 1,
        .truncated = true,
    };
  }
  return SequenceWindow{
      .first = from_sequence_number,
      .last = base::CheckAdd(from_sequence_number,
                             base::checked_cast<int64_t>(count - 1))
                  .ValueOrDie(),
      .truncated = truncated,
  };
}

void UpstreamReplayBuffer::PruneExpired() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  EvictExpired(clock_->NowTicks());
}

bool UpstreamReplayBuffer::Contains(int64_t sequence_number) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return FindEntry(sequence_number) != nullptr;
}

const browser_actuator::ActuatorUpstreamMessage* UpstreamReplayBuffer::Find(
    int64_t sequence_number) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const Entry* entry = FindEntry(sequence_number);
  return entry ? &entry->envelope : nullptr;
}

const UpstreamReplayBuffer::Entry* UpstreamReplayBuffer::FindEntry(
    int64_t sequence_number) const {
  if (sequence_number <= 0) {
    return nullptr;
  }
  auto it = std::lower_bound(entries_.begin(), entries_.end(), sequence_number,
                             [](const Entry& entry, int64_t target_seq) {
                               return entry.envelope.client_sequence_number() <
                                      target_seq;
                             });
  if (it != entries_.end() &&
      it->envelope.client_sequence_number() == sequence_number) {
    return &*it;
  }
  return nullptr;
}

void UpstreamReplayBuffer::AckThrough(int64_t sequence_number) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (sequence_number <= acked_through_sequence_number_) {
    return;
  }
  acked_through_sequence_number_ = sequence_number;
  oversized_sequences_.erase(oversized_sequences_.begin(),
                             oversized_sequences_.upper_bound(sequence_number));

  while (!entries_.empty() &&
         entries_.front().envelope.client_sequence_number() <=
             sequence_number) {
    CHECK_GE(total_bytes_, entries_.front().byte_size);
    total_bytes_ -= entries_.front().byte_size;
    entries_.pop_front();
    RecordUpstreamReplayEviction(UpstreamReplayEvictionReason::kAcked);
  }
}

browser_actuator::ControlCommand::UpstreamUnavailable::Reason
UpstreamReplayBuffer::ClassifyMissing(int64_t sequence_number) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  using Unavailable = browser_actuator::ControlCommand::UpstreamUnavailable;
  if (oversized_sequences_.contains(sequence_number)) {
    return Unavailable::REASON_OVERSIZED;
  }
  if (sequence_number > 0 && sequence_number <= max_evicted_sequence_number_) {
    return Unavailable::REASON_EVICTED;
  }
  return Unavailable::REASON_NOT_BUFFERED;
}

UpstreamReplayBuffer::Stats UpstreamReplayBuffer::GetStats() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Stats stats;
  stats.buffered_entries = entries_.size();
  stats.buffered_bytes = total_bytes_;
  if (!entries_.empty()) {
    stats.oldest_sequence_number =
        entries_.front().envelope.client_sequence_number();
    stats.newest_sequence_number =
        entries_.back().envelope.client_sequence_number();
  }
  stats.acked_through_sequence_number = acked_through_sequence_number_;
  stats.evicted_entries = evicted_entries_;
  return stats;
}

void UpstreamReplayBuffer::EvictFront(UpstreamReplayEvictionReason reason) {
  CHECK(!entries_.empty());
  CHECK_GE(total_bytes_, entries_.front().byte_size);
  max_evicted_sequence_number_ =
      std::max(max_evicted_sequence_number_,
               entries_.front().envelope.client_sequence_number());
  total_bytes_ -= entries_.front().byte_size;
  entries_.pop_front();
  ++evicted_entries_;
  RecordUpstreamReplayEviction(reason);
}

void UpstreamReplayBuffer::EvictExpired(base::TimeTicks now) {
  auto it = entries_.begin();
  while (it != entries_.end()) {
    if (!config_.max_age.is_positive() ||
        now - it->added_at >= config_.max_age) {
      CHECK_GE(total_bytes_, it->byte_size);
      max_evicted_sequence_number_ = std::max(
          max_evicted_sequence_number_, it->envelope.client_sequence_number());
      total_bytes_ -= it->byte_size;
      ++evicted_entries_;
      RecordUpstreamReplayEviction(UpstreamReplayEvictionReason::kAge);
      it = entries_.erase(it);
    } else {
      ++it;
    }
  }
}

}  // namespace stream_transport
