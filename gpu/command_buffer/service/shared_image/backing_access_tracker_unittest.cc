// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/service/shared_image/backing_access_tracker.h"

#include "testing/gtest/include/gtest/gtest.h"

namespace gpu {
namespace {

TEST(BackingAccessTrackerTest, ExclusiveWriteAccess) {
  BackingAccessTracker tracker(BackingAccessTracker::Mode::kExclusiveWrite);

  EXPECT_TRUE(tracker.BeginAccess(/*readonly=*/false));
  // Concurrent write and read must fail while a write is active.
  EXPECT_FALSE(tracker.BeginAccess(/*readonly=*/false));
  EXPECT_FALSE(tracker.BeginAccess(/*readonly=*/true));

  tracker.EndAccess(/*readonly=*/false);

  // Subsequent write succeeds after write ends.
  EXPECT_TRUE(tracker.BeginAccess(/*readonly=*/false));
  tracker.EndAccess(/*readonly=*/false);
}

TEST(BackingAccessTrackerTest, ConcurrentReadAccessBlocksWrite) {
  BackingAccessTracker tracker(BackingAccessTracker::Mode::kExclusiveWrite);

  EXPECT_TRUE(tracker.BeginAccess(/*readonly=*/true));
  EXPECT_TRUE(tracker.BeginAccess(/*readonly=*/true));

  // Write must fail while readers are active.
  EXPECT_FALSE(tracker.BeginAccess(/*readonly=*/false));

  tracker.EndAccess(/*readonly=*/true);
  // Still one active reader, so write must still fail.
  EXPECT_FALSE(tracker.BeginAccess(/*readonly=*/false));

  tracker.EndAccess(/*readonly=*/true);
  // All readers finished; write must now succeed.
  EXPECT_TRUE(tracker.BeginAccess(/*readonly=*/false));
  tracker.EndAccess(/*readonly=*/false);
}

TEST(BackingAccessTrackerTest, AllowConcurrentReadWrite) {
  BackingAccessTracker tracker(
      BackingAccessTracker::Mode::kAllowConcurrentReadWrite);

  // Start a write access; concurrent reads are allowed, concurrent writes fail.
  EXPECT_TRUE(tracker.BeginAccess(/*readonly=*/false));
  EXPECT_FALSE(tracker.BeginAccess(/*readonly=*/false));
  EXPECT_TRUE(tracker.BeginAccess(/*readonly=*/true));
  EXPECT_TRUE(tracker.BeginAccess(/*readonly=*/true));
  EXPECT_FALSE(tracker.BeginAccess(/*readonly=*/false));

  // Ending write while readers remain active allows starting a new write.
  tracker.EndAccess(/*readonly=*/false);
  EXPECT_TRUE(tracker.BeginAccess(/*readonly=*/false));
  EXPECT_FALSE(tracker.BeginAccess(/*readonly=*/false));

  // End all remaining accesses in interleaved order.
  tracker.EndAccess(/*readonly=*/true);
  tracker.EndAccess(/*readonly=*/false);
  tracker.EndAccess(/*readonly=*/true);
}

TEST(BackingAccessTrackerTest, DisabledAllowsConcurrentAccess) {
  BackingAccessTracker tracker(BackingAccessTracker::Mode::kDisabled);

  EXPECT_TRUE(tracker.BeginAccess(/*readonly=*/false));
  EXPECT_TRUE(tracker.BeginAccess(/*readonly=*/false));
  EXPECT_TRUE(tracker.BeginAccess(/*readonly=*/true));
  tracker.EndAccess(/*readonly=*/true);
  tracker.EndAccess(/*readonly=*/true);
  tracker.EndAccess(/*readonly=*/false);
}

}  // namespace
}  // namespace gpu
