// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/service/shared_image/backing_access_tracker.h"

#include "base/check.h"
#include "base/check_op.h"
#include "base/logging.h"

namespace gpu {

BackingAccessTracker::BackingAccessTracker(Mode mode) : mode_(mode) {}

BackingAccessTracker::~BackingAccessTracker() {
  DCHECK(!is_write_in_progress_);
  DCHECK_EQ(reads_in_progress_, 0u);
}

bool BackingAccessTracker::BeginAccess(bool readonly) {
  if (mode_ == Mode::kDisabled) {
    return true;
  }

  if (is_write_in_progress_ && (!readonly || mode_ == Mode::kExclusiveWrite)) {
    LOG(ERROR) << "Unable to begin " << (readonly ? "read" : "write")
               << " access because another write access is in progress";
    return false;
  }
  if (!readonly && reads_in_progress_ && mode_ == Mode::kExclusiveWrite) {
    LOG(ERROR) << "Unable to begin write access because a read access is in "
                  "progress";
    return false;
  }

  if (readonly) {
    ++reads_in_progress_;
  } else {
    is_write_in_progress_ = true;
  }
  return true;
}

void BackingAccessTracker::EndAccess(bool readonly) {
  if (mode_ == Mode::kDisabled) {
    return;
  }

  if (readonly) {
    CHECK_GT(reads_in_progress_, 0u);
    --reads_in_progress_;
  } else {
    CHECK(is_write_in_progress_);
    is_write_in_progress_ = false;
  }
}

}  // namespace gpu
