// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/decoder_stream_traits.h"

#include "base/memory/scoped_refptr.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "media/base/decoder_buffer.h"
#include "media/base/demuxer_stream.h"
#include "media/base/media_util.h"
#include "media/base/mock_filters.h"
#include "media/base/pipeline_status.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {

class VideoDecoderStreamTraitsTest : public testing::Test {
 protected:
  void DecodeKeyframe(base::TimeDelta timestamp) {
    auto buffer = base::MakeRefCounted<DecoderBuffer>(0);
    buffer->set_timestamp(timestamp);
    buffer->set_is_key_frame(true);
    traits_.OnDecode(*buffer);
  }

  base::TimeDelta GetKeyframeDistanceAverage() {
    base::test::TestFuture<const PipelineStatistics&> stats;
    traits_.ReportStatistics(stats.GetRepeatingCallback(),
                             /*bytes_decoded=*/0);
    return stats.Take().video_keyframe_distance_average;
  }

  NullMediaLog media_log_;
  MockDemuxerStream stream_{DemuxerStream::VIDEO};
  DecoderStreamTraits<DemuxerStream::VIDEO> traits_{&media_log_};
};

// Most videos start with a keyframe at zero. The distance from it to the next
// keyframe must be counted.
TEST_F(VideoDecoderStreamTraitsTest, KeyframeDistanceCountsKeyframeAtZero) {
  DecodeKeyframe(base::Seconds(0));
  DecodeKeyframe(base::Seconds(5));
  EXPECT_EQ(GetKeyframeDistanceAverage(), base::Seconds(5));
}

// A reset (e.g. a seek) starts a new distance. The gap across it is not a
// keyframe distance, and a keyframe at zero after it still starts one.
TEST_F(VideoDecoderStreamTraitsTest, KeyframeDistanceStartsOverAfterReset) {
  DecodeKeyframe(base::Seconds(0));
  DecodeKeyframe(base::Seconds(2));
  traits_.OnStreamReset(&stream_);
  DecodeKeyframe(base::Seconds(10));
  DecodeKeyframe(base::Seconds(14));
  EXPECT_EQ(GetKeyframeDistanceAverage(), base::Seconds(3));

  traits_.OnStreamReset(&stream_);
  DecodeKeyframe(base::Seconds(0));
  DecodeKeyframe(base::Seconds(6));
  EXPECT_EQ(GetKeyframeDistanceAverage(), base::Seconds(4));
}

// The gap across an end of stream (e.g. a config change) is not a keyframe
// distance.
TEST_F(VideoDecoderStreamTraitsTest,
       KeyframeDistanceStartsOverAfterEndOfStream) {
  DecodeKeyframe(base::Seconds(0));
  DecodeKeyframe(base::Seconds(2));
  traits_.OnDecode(*DecoderBuffer::CreateEOSBuffer());
  DecodeKeyframe(base::Seconds(10));
  DecodeKeyframe(base::Seconds(14));
  EXPECT_EQ(GetKeyframeDistanceAverage(), base::Seconds(3));
}

// After a decoder fallback, `DecoderStream` decodes the buffers it sent to the
// previous decoder again. The repeated keyframe is not a keyframe distance.
TEST_F(VideoDecoderStreamTraitsTest, KeyframeDistanceIgnoresRepeatedKeyframe) {
  DecodeKeyframe(base::Seconds(0));
  DecodeKeyframe(base::Seconds(0));
  DecodeKeyframe(base::Seconds(5));
  EXPECT_EQ(GetKeyframeDistanceAverage(), base::Seconds(5));
}

// The previous decoder may have been sent more than one keyframe. Going back
// to the first of them is not a keyframe distance either.
TEST_F(VideoDecoderStreamTraitsTest, KeyframeDistanceIgnoresGoingBack) {
  DecodeKeyframe(base::Seconds(0));
  DecodeKeyframe(base::Seconds(2));
  DecodeKeyframe(base::Seconds(0));
  DecodeKeyframe(base::Seconds(2));
  DecodeKeyframe(base::Seconds(4));
  EXPECT_EQ(GetKeyframeDistanceAverage(), base::Seconds(2));
}

}  // namespace media
