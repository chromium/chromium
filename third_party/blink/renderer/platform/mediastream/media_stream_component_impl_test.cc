// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/mediastream/media_stream_component_impl.h"

#include <cstdint>
#include <limits>
#include <memory>
#include <utility>

#include "base/test/gtest_util.h"
#include "base/test/task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/public/web/web_heap.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_source.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_track.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_source.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

namespace {

class ScopedNextUniqueIdForTesting {
 public:
  explicit ScopedNextUniqueIdForTesting(uint64_t next_id)
      : previous_next_id_(
            MediaStreamComponentImpl::SetNextUniqueIdForTesting(next_id)) {}
  ~ScopedNextUniqueIdForTesting() {
    MediaStreamComponentImpl::SetNextUniqueIdForTesting(previous_next_id_);
  }

 private:
  const uint64_t previous_next_id_;
};

class MediaStreamComponentImplTest : public testing::Test {
 public:
  void TearDown() override { WebHeap::CollectAllGarbageForTesting(); }

  MediaStreamComponentImpl* CreateAudioComponent(const String& id) {
    auto audio_source = std::make_unique<MediaStreamAudioSource>(
        scheduler::GetSingleThreadTaskRunnerForTesting(),
        /*is_local_source=*/true);
    auto* source = MakeGarbageCollected<MediaStreamSource>(
        id, MediaStreamSource::kTypeAudio, "audio_track", /*remote=*/false,
        std::move(audio_source));
    return MakeGarbageCollected<MediaStreamComponentImpl>(
        id, source, std::make_unique<MediaStreamAudioTrack>(/*is_local=*/true));
  }

 private:
  base::test::TaskEnvironment task_environment_;
};

TEST_F(MediaStreamComponentImplTest,
       UniqueIdIncreasesMonotonicallyAcross32BitBoundaries) {
  {
    constexpr uint64_t kInt32Max =
        static_cast<uint64_t>(std::numeric_limits<int32_t>::max());
    ScopedNextUniqueIdForTesting scoped_id(kInt32Max);

    MediaStreamComponentImpl* first = CreateAudioComponent("track_int32_max");
    MediaStreamComponentImpl* second = first->Clone();
    EXPECT_EQ(kInt32Max, first->UniqueId());
    EXPECT_EQ(kInt32Max + 1u, second->UniqueId());
  }

  {
    constexpr uint64_t kUint32Max =
        static_cast<uint64_t>(std::numeric_limits<uint32_t>::max());
    ScopedNextUniqueIdForTesting scoped_id(kUint32Max - 1u);

    MediaStreamComponentImpl* first = CreateAudioComponent("track_uint32_max");
    MediaStreamComponentImpl* second = first->Clone();
    MediaStreamComponentImpl* third = second->Clone();
    MediaStreamComponentImpl* fourth = third->Clone();

    EXPECT_EQ(kUint32Max - 1u, first->UniqueId());
    EXPECT_EQ(kUint32Max, second->UniqueId());
    EXPECT_EQ(kUint32Max + 1u, third->UniqueId());
    EXPECT_EQ(kUint32Max + 2u, fourth->UniqueId());
    EXPECT_NE(0u, third->UniqueId());
    EXPECT_NE(std::numeric_limits<uint64_t>::max(), second->UniqueId());
    EXPECT_NE(third->ToString().find("unique_id: 4294967296"), String::npos);
  }
}

TEST_F(MediaStreamComponentImplTest, GenerateUniqueIdRejectsInvalidValues) {
  constexpr uint64_t kMaxId = std::numeric_limits<uint64_t>::max();
  {
    ScopedNextUniqueIdForTesting scoped_id(kMaxId - 1u);
    MediaStreamComponentImpl* last_valid = CreateAudioComponent("last_valid");
    EXPECT_EQ(kMaxId - 1u, last_valid->UniqueId());
    EXPECT_CHECK_DEATH(CreateAudioComponent("max_id"));
  }
  EXPECT_CHECK_DEATH({
    MediaStreamComponentImpl::SetNextUniqueIdForTesting(0u);
    CreateAudioComponent("zero_id");
  });
}

}  // namespace

}  // namespace blink
