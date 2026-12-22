// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GPU_COMMAND_BUFFER_SERVICE_SHARED_IMAGE_BACKING_ACCESS_TRACKER_H_
#define GPU_COMMAND_BUFFER_SERVICE_SHARED_IMAGE_BACKING_ACCESS_TRACKER_H_

#include <cstdint>

#include "gpu/gpu_gles2_export.h"

namespace gpu {

// Tracks active read and write accesses for a SharedImageBacking and rejects
// disallowed concurrent access based on the configured Mode.
//
// This class is not thread-safe; callers that support concurrent multi-threaded
// access must hold the SharedImageBacking lock when calling BeginAccess() and
// EndAccess().
class GPU_GLES2_EXPORT BackingAccessTracker {
 public:
  enum class Mode {
    // Access is not tracked and all concurrent access is allowed.
    kDisabled,
    // Multiple concurrent reads are allowed, but writes are exclusive (no
    // concurrent write/write or read/write access).
    kExclusiveWrite,
    // Multiple concurrent reads and concurrent read/write access are allowed,
    // but concurrent write/write access is rejected.
    kAllowConcurrentReadWrite,
  };

  explicit BackingAccessTracker(Mode mode = Mode::kExclusiveWrite);
  BackingAccessTracker(const BackingAccessTracker&) = delete;
  BackingAccessTracker& operator=(const BackingAccessTracker&) = delete;
  ~BackingAccessTracker();

  // Attempts to begin a read or write access. Returns true if access is allowed
  // or false if a conflicting access is already in progress. Every call that
  // returns true must be paired with a matching EndAccess() call.
  bool BeginAccess(bool readonly);
  void EndAccess(bool readonly);

 private:
  const Mode mode_;
  bool is_write_in_progress_ = false;
  uint32_t reads_in_progress_ = 0;
};

}  // namespace gpu

#endif  // GPU_COMMAND_BUFFER_SERVICE_SHARED_IMAGE_BACKING_ACCESS_TRACKER_H_
