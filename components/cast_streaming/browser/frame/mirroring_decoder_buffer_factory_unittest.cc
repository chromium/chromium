// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cast_streaming/browser/frame/mirroring_decoder_buffer_factory.h"

#include <array>
#include <cstdint>

#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "media/base/decoder_buffer.h"
#include "media/base/timestamp_constants.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/openscreen/src/cast/streaming/public/encoded_frame.h"
#include "third_party/openscreen/src/cast/streaming/rtp_time.h"
#include "third_party/openscreen/src/platform/api/time.h"

namespace cast_streaming {
namespace {

constexpr int kAudioTimebase = 48000;
constexpr int kVideoTimebase = 90000;
constexpr std::array<uint8_t, 4> kFrameData = {0x01, 0x02, 0x03, 0x04};

openscreen::cast::EncodedFrame MakeFrame(
    openscreen::cast::RtpTimeTicks rtp_timestamp,
    openscreen::Clock::time_point reference_time,
    bool is_key_frame = true) {
  openscreen::cast::EncodedFrame frame;
  frame.dependency =
      is_key_frame ? openscreen::cast::EncodedFrame::Dependency::kKeyFrame
                   : openscreen::cast::EncodedFrame::Dependency::kDependent;
  frame.rtp_timestamp = rtp_timestamp;
  frame.reference_time = reference_time;
  return frame;
}

openscreen::cast::RtpTimeTicks RtpAt(std::chrono::microseconds offset,
                                     int timebase) {
  return openscreen::cast::RtpTimeTicks() +
         openscreen::cast::RtpTimeDelta::FromDuration(offset, timebase);
}

TEST(MirroringDecoderBufferFactoryTest,
     AlignsMismatchedAudioAndVideoRtpOriginsViaSharedReferenceTime) {
  auto origin = base::MakeRefCounted<
      MirroringDecoderBufferFactory::ReferenceTimeOrigin>();
  MirroringDecoderBufferFactory audio_factory(kAudioTimebase,
                                              media::kNoTimestamp, origin);
  MirroringDecoderBufferFactory video_factory(kVideoTimebase, base::Minutes(10),
                                              origin);

  const openscreen::Clock::time_point t0(std::chrono::seconds(100));

  // Simulate Remoting -> Mirroring renegotiation where the sender resets audio
  // RTP to 0 while video RTP continues from 11.95s, with both streams sharing
  // the same wall-clock reference_time timeline (18ms apart).
  auto audio0 = audio_factory.ToDecoderBuffer(
      MakeFrame(RtpAt(std::chrono::milliseconds(0), kAudioTimebase), t0),
      kFrameData);
  auto video0 = video_factory.ToDecoderBuffer(
      MakeFrame(RtpAt(std::chrono::milliseconds(11950), kVideoTimebase),
                t0 + std::chrono::milliseconds(18)),
      kFrameData);

  EXPECT_EQ(audio0->timestamp(), base::Milliseconds(0));
  EXPECT_EQ(video0->timestamp(), base::Milliseconds(18));

  auto audio1 = audio_factory.ToDecoderBuffer(
      MakeFrame(RtpAt(std::chrono::milliseconds(10), kAudioTimebase),
                t0 + std::chrono::milliseconds(10)),
      kFrameData);
  auto video1 = video_factory.ToDecoderBuffer(
      MakeFrame(RtpAt(std::chrono::milliseconds(11950) +
                          std::chrono::microseconds(33333),
                      kVideoTimebase),
                t0 + std::chrono::milliseconds(51), /*is_key_frame=*/false),
      kFrameData);

  EXPECT_EQ(audio1->timestamp(), base::Milliseconds(10));
  EXPECT_EQ(video1->timestamp(),
            base::Milliseconds(18) + base::Microseconds(33333));
  EXPECT_TRUE(video0->is_key_frame());
  EXPECT_FALSE(video1->is_key_frame());
}

TEST(MirroringDecoderBufferFactoryTest,
     AdvancesMonotonicallyByRtpDeltaDespiteReferenceTimeDrift) {
  auto origin = base::MakeRefCounted<
      MirroringDecoderBufferFactory::ReferenceTimeOrigin>();
  MirroringDecoderBufferFactory audio_factory(kAudioTimebase,
                                              media::kNoTimestamp, origin);

  const openscreen::Clock::time_point t0(std::chrono::seconds(50));

  auto frame0 = audio_factory.ToDecoderBuffer(
      MakeFrame(RtpAt(std::chrono::seconds(5), kAudioTimebase), t0),
      kFrameData);
  // RTCP clock-drift updates can shift reference_time forward or backward.
  // DecoderBuffer timestamps must still advance strictly by the RTP delta.
  auto frame1 = audio_factory.ToDecoderBuffer(
      MakeFrame(RtpAt(std::chrono::seconds(5) + std::chrono::milliseconds(10),
                      kAudioTimebase),
                t0 - std::chrono::milliseconds(25)),
      kFrameData);
  auto frame2 = audio_factory.ToDecoderBuffer(
      MakeFrame(RtpAt(std::chrono::seconds(5) + std::chrono::milliseconds(20),
                      kAudioTimebase),
                t0 + std::chrono::milliseconds(80)),
      kFrameData);

  EXPECT_EQ(frame0->timestamp(), base::Milliseconds(0));
  EXPECT_EQ(frame1->timestamp(), base::Milliseconds(10));
  EXPECT_EQ(frame2->timestamp(), base::Milliseconds(20));
}

TEST(MirroringDecoderBufferFactoryTest,
     PreservesLipSyncWhenVideoArrivesBeforeAudio) {
  auto origin = base::MakeRefCounted<
      MirroringDecoderBufferFactory::ReferenceTimeOrigin>();
  MirroringDecoderBufferFactory audio_factory(kAudioTimebase,
                                              media::kNoTimestamp, origin);
  MirroringDecoderBufferFactory video_factory(kVideoTimebase, base::Minutes(10),
                                              origin);

  const openscreen::Clock::time_point t0(std::chrono::seconds(200));

  // Video arrives first with a non-zero RTP origin; audio arrives second at
  // t0 + 20ms with RTP starting at 0.
  auto video0 = video_factory.ToDecoderBuffer(
      MakeFrame(RtpAt(std::chrono::milliseconds(11950), kVideoTimebase), t0),
      kFrameData);
  auto audio0 = audio_factory.ToDecoderBuffer(
      MakeFrame(RtpAt(std::chrono::milliseconds(0), kAudioTimebase),
                t0 + std::chrono::milliseconds(20)),
      kFrameData);
  auto audio1 = audio_factory.ToDecoderBuffer(
      MakeFrame(RtpAt(std::chrono::milliseconds(10), kAudioTimebase),
                t0 + std::chrono::milliseconds(30)),
      kFrameData);

  EXPECT_EQ(video0->timestamp(), base::Milliseconds(0));
  EXPECT_EQ(audio0->timestamp(), base::Milliseconds(20));
  EXPECT_EQ(audio1->timestamp(), base::Milliseconds(30));
}

TEST(MirroringDecoderBufferFactoryTest,
     ClampsNegativeInitialPlayoutTimeToZero) {
  const openscreen::Clock::time_point t0(std::chrono::seconds(200));

  // Video arrives first, then audio arrives with an earlier reference_time.
  {
    auto origin = base::MakeRefCounted<
        MirroringDecoderBufferFactory::ReferenceTimeOrigin>();
    MirroringDecoderBufferFactory audio_factory(kAudioTimebase,
                                                media::kNoTimestamp, origin);
    MirroringDecoderBufferFactory video_factory(kVideoTimebase,
                                                base::Minutes(10), origin);

    auto video0 = video_factory.ToDecoderBuffer(
        MakeFrame(RtpAt(std::chrono::milliseconds(11950), kVideoTimebase), t0),
        kFrameData);
    auto audio0 = audio_factory.ToDecoderBuffer(
        MakeFrame(RtpAt(std::chrono::milliseconds(0), kAudioTimebase),
                  t0 - std::chrono::milliseconds(20)),
        kFrameData);
    auto audio1 = audio_factory.ToDecoderBuffer(
        MakeFrame(RtpAt(std::chrono::milliseconds(10), kAudioTimebase),
                  t0 - std::chrono::milliseconds(10)),
        kFrameData);

    EXPECT_EQ(video0->timestamp(), base::Milliseconds(0));
    EXPECT_EQ(audio0->timestamp(), base::Milliseconds(0));
    EXPECT_EQ(audio1->timestamp(), base::Milliseconds(10));
  }

  // Audio arrives first, then a delayed video keyframe arrives >500ms earlier
  // than the origin. Video must stay non-negative so StartPlayingFrom never
  // goes negative.
  {
    auto origin = base::MakeRefCounted<
        MirroringDecoderBufferFactory::ReferenceTimeOrigin>();
    MirroringDecoderBufferFactory audio_factory(kAudioTimebase,
                                                media::kNoTimestamp, origin);
    MirroringDecoderBufferFactory video_factory(kVideoTimebase,
                                                base::Minutes(10), origin);

    auto audio0 = audio_factory.ToDecoderBuffer(
        MakeFrame(RtpAt(std::chrono::milliseconds(0), kAudioTimebase), t0),
        kFrameData);
    auto video0 = video_factory.ToDecoderBuffer(
        MakeFrame(RtpAt(std::chrono::milliseconds(11950), kVideoTimebase),
                  t0 - std::chrono::milliseconds(600)),
        kFrameData);

    EXPECT_EQ(audio0->timestamp(), base::Milliseconds(0));
    EXPECT_EQ(video0->timestamp(), base::Milliseconds(0));
  }
}

TEST(MirroringDecoderBufferFactoryTest, SeparateSessionsUseIndependentOrigins) {
  const openscreen::Clock::time_point t0(std::chrono::seconds(10));

  auto session1_origin = base::MakeRefCounted<
      MirroringDecoderBufferFactory::ReferenceTimeOrigin>();
  MirroringDecoderBufferFactory session1_video(
      kVideoTimebase, base::Minutes(10), session1_origin);
  auto s1_frame = session1_video.ToDecoderBuffer(
      MakeFrame(RtpAt(std::chrono::seconds(0), kVideoTimebase), t0),
      kFrameData);
  EXPECT_EQ(s1_frame->timestamp(), base::Milliseconds(0));

  // Renegotiation creates a fresh ReferenceTimeOrigin so timestamps re-anchor
  // at zero instead of carrying over the prior session's elapsed time.
  auto session2_origin = base::MakeRefCounted<
      MirroringDecoderBufferFactory::ReferenceTimeOrigin>();
  MirroringDecoderBufferFactory session2_video(
      kVideoTimebase, base::Minutes(10), session2_origin);
  auto s2_frame = session2_video.ToDecoderBuffer(
      MakeFrame(RtpAt(std::chrono::seconds(12), kVideoTimebase),
                t0 + std::chrono::seconds(12)),
      kFrameData);
  EXPECT_EQ(s2_frame->timestamp(), base::Milliseconds(0));
}

}  // namespace
}  // namespace cast_streaming
