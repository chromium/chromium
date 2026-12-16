// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/disk_cache/blockfile/rankings.h"

#include <algorithm>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "net/disk_cache/blockfile/disk_format.h"
#include "net/disk_cache/blockfile/storage_block.h"
#include "net/disk_cache/disk_cache_test_base.h"
#include "net/disk_cache/disk_cache_test_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using disk_cache::Addr;
using disk_cache::CacheRankingsBlock;
using disk_cache::RankingsBlockHandle;
using testing::ElementsAre;
using testing::Pair;

TEST_F(DiskCacheTest, RankingsBlockHandle_SimpleCtors) {
  {
    RankingsBlockHandle default_handle;
    EXPECT_TRUE(default_handle.IsBeforeFirst());
    EXPECT_FALSE(default_handle.IsPastLast());
    EXPECT_EQ(nullptr, default_handle.get());
    EXPECT_EQ(nullptr, default_handle.ExtractBlock());
    EXPECT_TRUE(default_handle.IsBeforeFirst());
    EXPECT_FALSE(default_handle.IsPastLast());
  }

  {
    RankingsBlockHandle before_handle = RankingsBlockHandle::BeforeFirst();
    EXPECT_TRUE(before_handle.IsBeforeFirst());
    EXPECT_FALSE(before_handle.IsPastLast());
    EXPECT_EQ(nullptr, before_handle.get());
    EXPECT_EQ(nullptr, before_handle.ExtractBlock());
    EXPECT_TRUE(before_handle.IsBeforeFirst());
    EXPECT_FALSE(before_handle.IsPastLast());
  }

  {
    RankingsBlockHandle after_handle = RankingsBlockHandle::PastLast();
    EXPECT_FALSE(after_handle.IsBeforeFirst());
    EXPECT_TRUE(after_handle.IsPastLast());
    EXPECT_EQ(nullptr, after_handle.get());
    // ExtractBlock puts it into BeforeFirst state.
    EXPECT_EQ(nullptr, after_handle.ExtractBlock());
    EXPECT_TRUE(after_handle.IsBeforeFirst());
    EXPECT_FALSE(after_handle.IsPastLast());
  }
}

TEST_F(DiskCacheTest, RankingsBlockHandle_Basic) {
  disk_cache::RankingsIteratorTracker tracker;

  base::FilePath filename = cache_path_.AppendASCII("a_test");
  auto file = base::MakeRefCounted<disk_cache::MappedFile>();
  ASSERT_TRUE(CreateCacheTestFile(filename));
  ASSERT_TRUE(file->Init(filename, 8192));

  Addr addr1(disk_cache::RANKINGS, /*max_blocks=*/1, /*block_file=*/0,
             /*index=*/5);
  auto ranking1 = std::make_unique<CacheRankingsBlock>(file.get(), addr1);
  CacheRankingsBlock* ranking1_alias = ranking1.get();

  EXPECT_EQ(0u, tracker.iterators_for_testing().size());

  // Making a handle registers it, and has proper address.
  RankingsBlockHandle handle1(tracker, std::move(ranking1));
  EXPECT_EQ(ranking1_alias, handle1.get());
  EXPECT_FALSE(handle1.IsBeforeFirst());
  EXPECT_FALSE(handle1.IsPastLast());
  EXPECT_EQ(handle1.get()->address(), addr1);
  EXPECT_THAT(tracker.iterators_for_testing(),
              ElementsAre(Pair(addr1.value(), &handle1)));

  // Now registers another one.
  Addr addr2(disk_cache::RANKINGS, /*max_blocks=*/1, /*block_file=*/0,
             /*index=*/12);
  auto ranking2 = std::make_unique<CacheRankingsBlock>(file.get(), addr2);
  CacheRankingsBlock* ranking2_alias = ranking2.get();
  EXPECT_EQ(1u, tracker.iterators_for_testing().size());
  RankingsBlockHandle handle2(tracker, std::move(ranking2));
  EXPECT_EQ(ranking2_alias, handle2.get());
  EXPECT_EQ(handle2.get()->address(), addr2);
  EXPECT_FALSE(handle2.IsBeforeFirst());
  EXPECT_FALSE(handle2.IsPastLast());
  EXPECT_THAT(tracker.iterators_for_testing(),
              ElementsAre(Pair(addr1.value(), &handle1),
                          Pair(addr2.value(), &handle2)));

  // Now move 2 -> 1 and make sure everything is updated.
  ranking1_alias = nullptr;
  handle1 = std::move(handle2);

  EXPECT_TRUE(handle2.IsBeforeFirst());
  EXPECT_FALSE(handle2.IsPastLast());
  EXPECT_EQ(nullptr, handle2.get());
  EXPECT_EQ(ranking2_alias, handle1.get());
  EXPECT_FALSE(handle1.IsBeforeFirst());
  EXPECT_FALSE(handle1.IsPastLast());
  EXPECT_THAT(tracker.iterators_for_testing(),
              ElementsAre(Pair(addr2.value(), &handle1)));

  // Create another entry using `addr2`.
  {
    auto ranking2b = std::make_unique<CacheRankingsBlock>(file.get(), addr2);

    RankingsBlockHandle handle2b(tracker, std::move(ranking2b));
    EXPECT_THAT(tracker.iterators_for_testing(),
                ElementsAre(Pair(addr2.value(), &handle1),
                            Pair(addr2.value(), &handle2b)));
  }

  // Going out of scope cleans up the proper mapping.
  EXPECT_THAT(tracker.iterators_for_testing(),
              ElementsAre(Pair(addr2.value(), &handle1)));

  // Extract works, and unregisters the entry.
  auto extracted = handle1.ExtractBlock();
  EXPECT_EQ(extracted.get(), ranking2_alias);
  EXPECT_TRUE(handle1.IsBeforeFirst());
  EXPECT_THAT(tracker.iterators_for_testing(), ElementsAre());
}
