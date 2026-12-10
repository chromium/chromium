// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/webgpu/dawn_testing_command_serializer.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/sequence_checker.h"
#include "base/synchronization/lock.h"

namespace gpu::webgpu {

DawnTestingCommandSerializer::DawnTestingCommandSerializer(bool stage_on_flush)
    : stage_on_flush_(stage_on_flush) {
  DETACH_FROM_SEQUENCE(consumer_sequence_checker_);
}

DawnTestingCommandSerializer::~DawnTestingCommandSerializer() = default;

void DawnTestingCommandSerializer::SetHandler(
    dawn::wire::CommandHandler* handler) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(consumer_sequence_checker_);
  handler_ = handler;
}

size_t DawnTestingCommandSerializer::GetMaximumAllocationSize() const {
  return kMaxAllocationSize;
}

DawnTestingCommandSerializer::CommandSpace
DawnTestingCommandSerializer::GetCommandSpace(size_t size) {
  if (!stage_on_flush_) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(consumer_sequence_checker_);
  }
  if (size > kMaxAllocationSize) {
    return std::nullopt;
  }
  if (size == 0) {
    return CommandSpace(std::in_place);
  }
  // If `active_chunk_` does not have enough room, stage (and when synchronous,
  // drain) it. Loop because re-entrant writes during `Drain()` may allocate
  // and fill another `active_chunk_`.
  while (active_chunk_ && kMaxAllocationSize - active_chunk_->offset < size) {
    StageActiveChunk();
    if (!stage_on_flush_ && !draining_ && !Drain()) {
      return std::nullopt;
    }
  }
  if (!active_chunk_) {
    base::AutoLock auto_lock(ready_lock_);
    active_chunk_ =
        free_chunk_ ? std::move(free_chunk_) : std::make_unique<CommandChunk>();
  }
  CHECK(active_chunk_);
  base::span<std::byte> result =
      base::span(active_chunk_->buffer).subspan(active_chunk_->offset, size);
  active_chunk_->offset += size;
  return CommandSpace(std::in_place, result.data(), result.size());
}

bool DawnTestingCommandSerializer::Flush() {
  StageActiveChunk();
  if (stage_on_flush_) {
    return true;
  }
  return Drain();
}

bool DawnTestingCommandSerializer::Drain() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(consumer_sequence_checker_);
  if (!handler_) {
    return false;
  }
  if (draining_) {
    return true;
  }
  base::AutoReset<bool> draining(&draining_, true);

  if (!stage_on_flush_) {
    StageActiveChunk();
  }

  bool success = true;
  while (success && handler_) {
    std::unique_ptr<CommandChunk> chunk;
    {
      base::AutoLock auto_lock(ready_lock_);
      if (ready_chunks_.empty()) {
        break;
      }
      chunk = std::move(ready_chunks_.front());
      ready_chunks_.pop_front();
    }

    base::span<const std::byte> flush_range =
        base::span(chunk->buffer).first(chunk->offset);
    success =
        handler_->HandleCommands({flush_range.data(), flush_range.size()});

    chunk->offset = 0;
    base::AutoLock auto_lock(ready_lock_);
    free_chunk_ = std::move(chunk);
  }
  return success;
}

bool DawnTestingCommandSerializer::Empty() const {
  base::AutoLock auto_lock(ready_lock_);
  if (!ready_chunks_.empty()) {
    return false;
  }
  if (stage_on_flush_) {
    return true;
  }
  DCHECK_CALLED_ON_VALID_SEQUENCE(consumer_sequence_checker_);
  return !active_chunk_ || active_chunk_->offset == 0;
}

void DawnTestingCommandSerializer::StageActiveChunk() {
  if (active_chunk_ && active_chunk_->offset > 0) {
    base::AutoLock auto_lock(ready_lock_);
    ready_chunks_.push_back(std::move(active_chunk_));
  }
}

}  // namespace gpu::webgpu
