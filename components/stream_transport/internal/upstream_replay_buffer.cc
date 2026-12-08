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
  if (seq <= 0) {
    return;
  }

  const base::TimeTicks now = clock_->NowTicks();
  EvictExpired(now);

  const size_t entry_bytes = envelope.ByteSizeLong();
  std::optional<UpstreamReplayEvictionReason> reject_reason;
  if (entry_bytes > config_.max_bytes) {
    reject_reason = UpstreamReplayEvictionReason::kOversized;
  } else if (config_.max_entries == 0) {
    reject_reason = UpstreamReplayEvictionReason::kCountCap;
  } else if (!config_.max_age.is_positive()) {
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
  stats.evicted_entries = evicted_entries_;
  return stats;
}

void UpstreamReplayBuffer::EvictFront(UpstreamReplayEvictionReason reason) {
  CHECK(!entries_.empty());
  CHECK_GE(total_bytes_, entries_.front().byte_size);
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
