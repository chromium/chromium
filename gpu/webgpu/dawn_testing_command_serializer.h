// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GPU_WEBGPU_DAWN_TESTING_COMMAND_SERIALIZER_H_
#define GPU_WEBGPU_DAWN_TESTING_COMMAND_SERIALIZER_H_

#include <array>
#include <cstddef>
#include <memory>
#include <utility>

#include "base/containers/circular_deque.h"
#include "base/memory/raw_ptr.h"
#include "base/sequence_checker.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "third_party/dawn/include/dawn/wire/Wire.h"

namespace gpu::webgpu {

// In-memory `dawn::wire::CommandSerializer` for unit tests that run a
// `dawn::wire::WireClient` and `dawn::wire::WireServer` in the same process.
//
// Commands are written into owned 1 MiB chunks so delivering commands to
// `handler_` never aliases an active serialization buffer on re-entrant writes.
// When `stage_on_flush` is false (default), `Flush()` synchronously delivers
// buffered commands to `handler_`. When `stage_on_flush` is true,
// `GetCommandSpace()` and `Flush()` only publish completed chunks into a
// lock-protected queue and never invoke `CommandHandler::HandleCommands()`;
// callers deliver staged chunks strictly on the owning sequence via `Drain()`.
class DawnTestingCommandSerializer : public dawn::wire::CommandSerializer {
 public:
  using CommandSpace =
      decltype(std::declval<dawn::wire::CommandSerializer>().GetCommandSpace(
          0));

  explicit DawnTestingCommandSerializer(bool stage_on_flush = false);
  ~DawnTestingCommandSerializer() override;

  DawnTestingCommandSerializer(const DawnTestingCommandSerializer&) = delete;
  DawnTestingCommandSerializer& operator=(const DawnTestingCommandSerializer&) =
      delete;

  void SetHandler(dawn::wire::CommandHandler* handler);

  size_t GetMaximumAllocationSize() const override;
  CommandSpace GetCommandSpace(size_t size) override;
  bool Flush() override;

  // Delivers all staged chunks to `handler_` on the consumer sequence.
  bool Drain();

  bool Empty() const;

 private:
  static constexpr size_t kMaxAllocationSize = 1024 * 1024;

  struct CommandChunk {
    size_t offset = 0;
    alignas(8) std::array<std::byte, kMaxAllocationSize> buffer = {};
  };

  void StageActiveChunk();

  const bool stage_on_flush_;

  // Accessed only by the command producer (the owning sequence when
  // `!stage_on_flush_`, or `WireServer` under `Server::mSerializer`'s lock
  // when `stage_on_flush_`).
  std::unique_ptr<CommandChunk> active_chunk_;

  mutable base::Lock ready_lock_;
  std::unique_ptr<CommandChunk> free_chunk_ GUARDED_BY(ready_lock_);
  base::circular_deque<std::unique_ptr<CommandChunk>> ready_chunks_
      GUARDED_BY(ready_lock_);

  SEQUENCE_CHECKER(consumer_sequence_checker_);
  raw_ptr<dawn::wire::CommandHandler> handler_ = nullptr;
  bool draining_ = false;
};

}  // namespace gpu::webgpu

#endif  // GPU_WEBGPU_DAWN_TESTING_COMMAND_SERIALIZER_H_
