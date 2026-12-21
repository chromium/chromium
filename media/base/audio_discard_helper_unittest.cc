// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/audio_discard_helper.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <limits>
#include <memory>
#include <optional>

#include "base/numerics/safe_conversions.h"
#include "base/time/time.h"
#include "media/base/audio_buffer.h"
#include "media/base/audio_bus.h"
#include "media/base/decoder_buffer.h"
#include "media/base/decoder_buffer_side_data.h"
#include "media/base/test_helpers.h"
#include "media/base/timestamp_constants.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {

static constexpr float kDataStep = 0.01f;
static constexpr size_t kSampleRate = 48000;

static AudioDiscardHelper::TimeInfo CreateTimeInfo(base::TimeDelta timestamp,
                                                   base::TimeDelta duration) {
  AudioDiscardHelper::TimeInfo time_info;
  time_info.timestamp = timestamp;
  time_info.duration = duration;
  return time_info;
}

static scoped_refptr<AudioBuffer> CreateDecodedBuffer(int frames) {
  return MakeAudioBuffer(kSampleFormatPlanarF32, CHANNEL_LAYOUT_MONO, 1,
                         kSampleRate, 0.0f, kDataStep, frames, kNoTimestamp);
}

static float ExtractDecodedData(const AudioBuffer& buffer, int index) {
  // This is really inefficient, but we can't access the raw AudioBuffer if any
  // start trimming has been applied.
  std::unique_ptr<AudioBus> temp_bus =
      AudioBus::Create(buffer.channel_count(), 1);
  buffer.ReadFrames(1, index, 0, temp_bus.get());
  return temp_bus->channel(0)[0] * std::numeric_limits<uint16_t>::max();
}

TEST(AudioDiscardHelperTest, TimeDeltaToFrames) {
  AudioDiscardHelper discard_helper(kSampleRate, 0, false);

  EXPECT_EQ(0u, discard_helper.TimeDeltaToFrames(base::TimeDelta()));
  EXPECT_EQ(kSampleRate / 100,
            discard_helper.TimeDeltaToFrames(base::Milliseconds(10)));

  // Ensure partial frames are rounded down correctly.  The equation below
  // calculates a frame count with a fractional part < 0.5.
  const int small_remainder =
      base::Time::kMicrosecondsPerSecond * (kSampleRate - 0.9) / kSampleRate;
  EXPECT_EQ(kSampleRate - 1, discard_helper.TimeDeltaToFrames(
                                 base::Microseconds(small_remainder)));

  // Ditto, but rounded up using a fractional part > 0.5.
  const int large_remainder =
      base::Time::kMicrosecondsPerSecond * (kSampleRate - 0.4) / kSampleRate;
  EXPECT_EQ(kSampleRate, discard_helper.TimeDeltaToFrames(
                             base::Microseconds(large_remainder)));

  // Values overflowing `size_t` clamp cleanly rather than triggering UB.
  EXPECT_EQ(std::numeric_limits<size_t>::max(),
            discard_helper.TimeDeltaToFrames(kInfiniteDuration));
  EXPECT_EQ(base::ClampRound<size_t>(base::TimeDelta::FiniteMax().InSecondsF() *
                                     kSampleRate),
            discard_helper.TimeDeltaToFrames(base::TimeDelta::FiniteMax()));
}

TEST(AudioDiscardHelperTest, BasicProcessBuffers) {
  AudioDiscardHelper discard_helper(kSampleRate, 0, false);
  ASSERT_FALSE(discard_helper.initialized());

  const base::TimeDelta kTimestamp = base::TimeDelta();

  // Use an estimated duration which doesn't match the number of decoded frames
  // to ensure the helper is correctly setting durations based on output frames.
  const base::TimeDelta kEstimatedDuration = base::Milliseconds(9);
  const base::TimeDelta kActualDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kActualDuration);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kTimestamp, kEstimatedDuration);
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);

  // Verify the basic case where nothing is discarded.
  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  ASSERT_TRUE(discard_helper.initialized());
  EXPECT_EQ(kTimestamp, decoded_buffer->timestamp());
  EXPECT_EQ(kActualDuration, decoded_buffer->duration());
  EXPECT_EQ(kTestFrames, decoded_buffer->frame_count());

  // Verify a Reset() takes us back to an uninitialized state.
  discard_helper.Reset(0);
  ASSERT_FALSE(discard_helper.initialized());

  // Verify a NULL output buffer returns false.
  ASSERT_FALSE(discard_helper.ProcessBuffers(time_info, nullptr));
}

TEST(AudioDiscardHelperTest, NegativeTimestampPreserved) {
  AudioDiscardHelper discard_helper(kSampleRate, 0, false);
  ASSERT_FALSE(discard_helper.initialized());

  const base::TimeDelta kTimestamp = -base::Seconds(1);
  const base::TimeDelta kDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kDuration);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kTimestamp, kDuration);
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);

  // Verify the basic case where nothing is discarded.
  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  ASSERT_TRUE(discard_helper.initialized());
  EXPECT_EQ(kTimestamp, decoded_buffer->timestamp());
  EXPECT_EQ(kDuration, decoded_buffer->duration());
  EXPECT_EQ(kTestFrames, decoded_buffer->frame_count());
}

TEST(AudioDiscardHelperTest, ProcessBuffersWithInitialDiscard) {
  AudioDiscardHelper discard_helper(kSampleRate, 0, false);
  ASSERT_FALSE(discard_helper.initialized());

  const base::TimeDelta kTimestamp = base::TimeDelta();
  const base::TimeDelta kDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kDuration);

  // Tell the helper we want to discard half of the initial frames.
  const int kDiscardFrames = kTestFrames / 2;
  discard_helper.Reset(kDiscardFrames);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kTimestamp, kDuration);
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);

  // Verify half the frames end up discarded.
  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  ASSERT_TRUE(discard_helper.initialized());
  EXPECT_EQ(kTimestamp, decoded_buffer->timestamp());
  EXPECT_EQ(kDuration / 2, decoded_buffer->duration());
  EXPECT_EQ(kDiscardFrames, decoded_buffer->frame_count());
  ASSERT_FLOAT_EQ(kDiscardFrames * kDataStep,
                  ExtractDecodedData(*decoded_buffer, 0));
}

TEST(AudioDiscardHelperTest, ProcessBuffersWithLargeInitialDiscard) {
  AudioDiscardHelper discard_helper(kSampleRate, 0, false);
  ASSERT_FALSE(discard_helper.initialized());

  const base::TimeDelta kTimestamp = base::TimeDelta();
  const base::TimeDelta kDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kDuration);

  // Tell the helper we want to discard 1.5 buffers worth of frames.
  discard_helper.Reset(kTestFrames * 1.5);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kTimestamp, kDuration);
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);

  // The first call should fail since no output buffer remains.
  ASSERT_FALSE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  ASSERT_TRUE(discard_helper.initialized());

  // Generate another set of buffers and expect half the output frames.
  time_info = CreateTimeInfo(kTimestamp + kDuration, kDuration);
  decoded_buffer = CreateDecodedBuffer(kTestFrames);
  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));

  // The timestamp should match that of the initial buffer.
  const int kDiscardFrames = kTestFrames / 2;
  EXPECT_EQ(kTimestamp, decoded_buffer->timestamp());
  EXPECT_EQ(kDuration / 2, decoded_buffer->duration());
  EXPECT_EQ(kDiscardFrames, decoded_buffer->frame_count());
  ASSERT_FLOAT_EQ(kDiscardFrames * kDataStep,
                  ExtractDecodedData(*decoded_buffer, 0));
}

TEST(AudioDiscardHelperTest, AllowNonMonotonicTimestamps) {
  AudioDiscardHelper discard_helper(kSampleRate, 0, false);
  ASSERT_FALSE(discard_helper.initialized());

  const base::TimeDelta kTimestamp = base::TimeDelta();
  const base::TimeDelta kDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kDuration);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kTimestamp, kDuration);
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);

  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  ASSERT_TRUE(discard_helper.initialized());
  EXPECT_EQ(kTimestamp, decoded_buffer->timestamp());
  EXPECT_EQ(kDuration, decoded_buffer->duration());
  EXPECT_EQ(kTestFrames, decoded_buffer->frame_count());

  // Process the same input buffer again to ensure input timestamps which go
  // backwards in time are not errors.
  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  EXPECT_EQ(kTimestamp + kDuration, decoded_buffer->timestamp());
  EXPECT_EQ(kDuration, decoded_buffer->duration());
  EXPECT_EQ(kTestFrames, decoded_buffer->frame_count());
}

TEST(AudioDiscardHelperTest, DiscardEndPadding) {
  AudioDiscardHelper discard_helper(kSampleRate, 0, false);
  ASSERT_FALSE(discard_helper.initialized());

  const base::TimeDelta kTimestamp = base::TimeDelta();
  const base::TimeDelta kDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kDuration);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kTimestamp, kDuration);
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);

  // Set a discard padding equivalent to half the buffer.
  time_info.discard_padding = std::make_pair(base::TimeDelta(), kDuration / 2);

  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  ASSERT_TRUE(discard_helper.initialized());
  EXPECT_EQ(kTimestamp, decoded_buffer->timestamp());
  EXPECT_EQ(kDuration / 2, decoded_buffer->duration());
  EXPECT_EQ(kTestFrames / 2, decoded_buffer->frame_count());
}

TEST(AudioDiscardHelperTest, BadDiscardEndPadding) {
  AudioDiscardHelper discard_helper(kSampleRate, 0, false);
  ASSERT_FALSE(discard_helper.initialized());

  const base::TimeDelta kTimestamp = base::TimeDelta();
  const base::TimeDelta kDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kDuration);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kTimestamp, kDuration);
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);

  // Set a discard padding equivalent to double the buffer size.
  time_info.discard_padding = std::make_pair(base::TimeDelta(), kDuration * 2);

  // Verify the end discard padding is rejected.
  ASSERT_FALSE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  ASSERT_TRUE(discard_helper.initialized());
}

TEST(AudioDiscardHelperTest, InitialDiscardAndDiscardEndPadding) {
  AudioDiscardHelper discard_helper(kSampleRate, 0, false);
  ASSERT_FALSE(discard_helper.initialized());

  const base::TimeDelta kTimestamp = base::TimeDelta();
  const base::TimeDelta kDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kDuration);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kTimestamp, kDuration);
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);

  // Set a discard padding equivalent to a quarter of the buffer.
  time_info.discard_padding = std::make_pair(base::TimeDelta(), kDuration / 4);

  // Set an initial discard of a quarter of the buffer.
  const int kDiscardFrames = kTestFrames / 4;
  discard_helper.Reset(kDiscardFrames);

  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  ASSERT_TRUE(discard_helper.initialized());
  EXPECT_EQ(kTimestamp, decoded_buffer->timestamp());
  EXPECT_EQ(kDuration / 2, decoded_buffer->duration());
  EXPECT_EQ(kTestFrames / 2, decoded_buffer->frame_count());
  ASSERT_FLOAT_EQ(kDiscardFrames * kDataStep,
                  ExtractDecodedData(*decoded_buffer, 0));
}

TEST(AudioDiscardHelperTest, InitialDiscardAndDiscardPadding) {
  AudioDiscardHelper discard_helper(kSampleRate, 0, false);
  ASSERT_FALSE(discard_helper.initialized());

  const base::TimeDelta kTimestamp = base::TimeDelta();
  const base::TimeDelta kDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kDuration);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kTimestamp, kDuration);
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);

  // Set all the discard values to be different to ensure each is properly used.
  const int kDiscardFrames = kTestFrames / 4;
  time_info.discard_padding = std::make_pair(kDuration / 8, kDuration / 16);
  discard_helper.Reset(kDiscardFrames);

  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  ASSERT_TRUE(discard_helper.initialized());
  EXPECT_EQ(kTimestamp, decoded_buffer->timestamp());
  EXPECT_EQ(kDuration - kDuration / 4 - kDuration / 8 - kDuration / 16,
            decoded_buffer->duration());
  EXPECT_EQ(kTestFrames - kTestFrames / 4 - kTestFrames / 8 - kTestFrames / 16,
            decoded_buffer->frame_count());
}

TEST(AudioDiscardHelperTest, InitialDiscardAndDiscardPaddingAndDecoderDelay) {
  // Use a decoder delay of 5ms.
  const int kDecoderDelay = kSampleRate / 100 / 2;
  AudioDiscardHelper discard_helper(kSampleRate, kDecoderDelay, false);
  ASSERT_FALSE(discard_helper.initialized());
  discard_helper.Reset(kDecoderDelay);

  const base::TimeDelta kTimestamp = base::TimeDelta();
  const base::TimeDelta kDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kDuration);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kTimestamp, kDuration);
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);

  // Set a discard padding equivalent to half of the buffer.
  time_info.discard_padding = std::make_pair(kDuration / 2, base::TimeDelta());

  // All of the first buffer should be discarded, half from the initial delay
  // and another half from the front discard padding.
  //
  //    Encoded                   Discard Delay
  //   |--------|     |---------|     |----|
  //   |AAAAAAAA| --> |....|AAAA| --> |AAAA| -------> NULL
  //   |--------|     |---------|     |----|
  //                    Decoded               Discard Front Padding
  //
  ASSERT_FALSE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  ASSERT_TRUE(discard_helper.initialized());

  // Processing another buffer that has front discard set to half the buffer's
  // duration should discard the back half of the buffer since kDecoderDelay is
  // half a buffer.  The end padding should not be discarded until another
  // buffer is processed.  kDuration / 4 is chosen for the end discard since it
  // will force the end discard to start after position zero within the next
  // decoded buffer.
  //
  //    Encoded                    Discard Front Padding (from B)
  //   |--------|     |---------|             |----|
  //   |BBBBBBBB| --> |AAAA|BBBB| ----------> |AAAA|
  //   |--------|     |---------|             |----|
  //                    Decoded
  //           (includes carryover from A)
  //
  time_info.timestamp += kDuration;
  time_info.discard_padding = std::make_pair(kDuration / 2, kDuration / 4);
  decoded_buffer = CreateDecodedBuffer(kTestFrames);
  ASSERT_FLOAT_EQ(0.0f, ExtractDecodedData(*decoded_buffer, 0));
  ASSERT_NEAR(kDecoderDelay * kDataStep,
              ExtractDecodedData(*decoded_buffer, kDecoderDelay),
              kDataStep / 1000);
  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  EXPECT_EQ(kTimestamp, decoded_buffer->timestamp());
  EXPECT_EQ(kDuration / 2, decoded_buffer->duration());
  EXPECT_EQ(kTestFrames / 2, decoded_buffer->frame_count());

  // Verify it was actually the latter half of the buffer that was removed.
  ASSERT_FLOAT_EQ(0.0f, ExtractDecodedData(*decoded_buffer, 0));

  // Verify the end discard padding is carried over to the next buffer.  Use
  // kDuration / 2 for the end discard padding so that the next buffer has its
  // start entirely discarded.
  //
  //    Encoded                      Discard End Padding (from B)
  //   |--------|     |---------|             |-------|
  //   |CCCCCCCC| --> |BBBB|CCCC| ----------> |BB|CCCC|
  //   |--------|     |---------|             |-------|
  //                    Decoded
  //           (includes carryover from B)
  //
  time_info.timestamp += kDuration;
  time_info.discard_padding = std::make_pair(base::TimeDelta(), kDuration / 2);
  decoded_buffer = CreateDecodedBuffer(kTestFrames);
  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  EXPECT_EQ(kTimestamp + kDuration / 2, decoded_buffer->timestamp());
  EXPECT_EQ(3 * kDuration / 4, decoded_buffer->duration());
  EXPECT_EQ(3 * kTestFrames / 4, decoded_buffer->frame_count());

  // Verify it was actually the second quarter of the buffer that was removed.
  const int kDiscardFrames = kTestFrames / 4;
  ASSERT_FLOAT_EQ(0.0f, ExtractDecodedData(*decoded_buffer, 0));
  ASSERT_FLOAT_EQ(
      kDiscardFrames * 2 * kDataStep,
      ExtractDecodedData(*decoded_buffer, kDecoderDelay - kDiscardFrames));

  // One last test to ensure carryover discard from the start works.
  //
  //    Encoded                      Discard End Padding (from C)
  //   |--------|     |---------|             |----|
  //   |DDDDDDDD| --> |CCCC|DDDD| ----------> |DDDD|
  //   |--------|     |---------|             |----|
  //                    Decoded
  //           (includes carryover from C)
  //
  time_info.timestamp += kDuration;
  time_info.discard_padding = DecoderBuffer::DiscardPadding();
  decoded_buffer = CreateDecodedBuffer(kTestFrames);
  ASSERT_FLOAT_EQ(0.0f, ExtractDecodedData(*decoded_buffer, 0));
  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  EXPECT_EQ(kTimestamp + kDuration / 2 + 3 * kDuration / 4,
            decoded_buffer->timestamp());
  EXPECT_EQ(kDuration / 2, decoded_buffer->duration());
  EXPECT_EQ(kTestFrames / 2, decoded_buffer->frame_count());
  ASSERT_FLOAT_EQ(kTestFrames / 2 * kDataStep,
                  ExtractDecodedData(*decoded_buffer, 0));
}

TEST(AudioDiscardHelperTest, DelayedDiscardInitialDiscardAndDiscardPadding) {
  AudioDiscardHelper discard_helper(kSampleRate, 0, true);
  ASSERT_FALSE(discard_helper.initialized());

  const base::TimeDelta kTimestamp = base::TimeDelta();
  const base::TimeDelta kDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kDuration);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kTimestamp, kDuration);

  // Set all the discard values to be different to ensure each is properly used.
  const int kDiscardFrames = kTestFrames / 4;
  time_info.discard_padding = std::make_pair(kDuration / 8, kDuration / 16);
  discard_helper.Reset(kDiscardFrames);

  // Verify nothing is output for the first buffer, yet initialized is true.
  ASSERT_FALSE(discard_helper.ProcessBuffers(time_info, nullptr));
  ASSERT_TRUE(discard_helper.initialized());

  // Create an encoded buffer with no discard padding.
  time_info = CreateTimeInfo(kTimestamp + kDuration, kDuration);
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);

  // Verify that when the decoded buffer is consumed, the discards from the
  // previous encoded buffer are applied.
  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  EXPECT_EQ(kTimestamp, decoded_buffer->timestamp());
  EXPECT_EQ(kDuration - kDuration / 4 - kDuration / 8 - kDuration / 16,
            decoded_buffer->duration());
  EXPECT_EQ(kTestFrames - kTestFrames / 4 - kTestFrames / 8 - kTestFrames / 16,
            decoded_buffer->frame_count());
}

TEST(AudioDiscardHelperTest, CompleteDiscard) {
  AudioDiscardHelper discard_helper(kSampleRate, 0, false);
  ASSERT_FALSE(discard_helper.initialized());

  const base::TimeDelta kTimestamp = base::TimeDelta();
  const base::TimeDelta kDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kDuration);
  discard_helper.Reset(0);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kTimestamp, kDuration);
  time_info.discard_padding =
      std::make_pair(kInfiniteDuration, base::TimeDelta());
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);

  // Verify all of the first buffer is discarded.
  ASSERT_FALSE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  ASSERT_TRUE(discard_helper.initialized());
  time_info.timestamp = kTimestamp + kDuration;
  time_info.discard_padding = DecoderBuffer::DiscardPadding();

  // Verify a second buffer goes through untouched.
  decoded_buffer = CreateDecodedBuffer(kTestFrames / 2);
  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  EXPECT_EQ(kTimestamp, decoded_buffer->timestamp());
  EXPECT_EQ(kDuration / 2, decoded_buffer->duration());
  EXPECT_EQ(kTestFrames / 2, decoded_buffer->frame_count());
  ASSERT_FLOAT_EQ(0.0f, ExtractDecodedData(*decoded_buffer, 0));
}

TEST(AudioDiscardHelperTest, CompleteDiscardWithDelayedDiscard) {
  AudioDiscardHelper discard_helper(kSampleRate, 0, true);
  ASSERT_FALSE(discard_helper.initialized());

  const base::TimeDelta kTimestamp = base::TimeDelta();
  const base::TimeDelta kDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kDuration);
  discard_helper.Reset(0);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kTimestamp, kDuration);
  time_info.discard_padding =
      std::make_pair(kInfiniteDuration, base::TimeDelta());
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);

  // Setup a delayed discard.
  ASSERT_FALSE(discard_helper.ProcessBuffers(time_info, nullptr));
  ASSERT_TRUE(discard_helper.initialized());

  // Verify the first output buffer is dropped.
  time_info.timestamp = kTimestamp + kDuration;
  time_info.discard_padding = DecoderBuffer::DiscardPadding();
  ASSERT_FALSE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));

  // Verify the second buffer goes through untouched.
  time_info.timestamp = kTimestamp + 2 * kDuration;
  decoded_buffer = CreateDecodedBuffer(kTestFrames / 2);
  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  EXPECT_EQ(kTimestamp, decoded_buffer->timestamp());
  EXPECT_EQ(kDuration / 2, decoded_buffer->duration());
  EXPECT_EQ(kTestFrames / 2, decoded_buffer->frame_count());
  ASSERT_FLOAT_EQ(0.0f, ExtractDecodedData(*decoded_buffer, 0));
}

TEST(AudioDiscardHelperTest, CompleteDiscardWithInitialDiscardDecoderDelay) {
  // Use a decoder delay of 5ms.
  const int kDecoderDelay = kSampleRate / 100 / 2;
  AudioDiscardHelper discard_helper(kSampleRate, kDecoderDelay, false);
  ASSERT_FALSE(discard_helper.initialized());
  discard_helper.Reset(kDecoderDelay);

  const base::TimeDelta kTimestamp = base::TimeDelta();
  const base::TimeDelta kDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kDuration);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kTimestamp, kDuration);
  time_info.discard_padding =
      std::make_pair(kInfiniteDuration, base::TimeDelta());
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);

  // Verify all of the first buffer is discarded.
  ASSERT_FALSE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  ASSERT_TRUE(discard_helper.initialized());
  time_info.timestamp = kTimestamp + kDuration;
  time_info.discard_padding = DecoderBuffer::DiscardPadding();

  // Verify 5ms off the front of the second buffer is discarded.
  decoded_buffer = CreateDecodedBuffer(kTestFrames * 2);
  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  EXPECT_EQ(kTimestamp, decoded_buffer->timestamp());
  EXPECT_EQ(kDuration * 2 - kDuration / 2, decoded_buffer->duration());
  EXPECT_EQ(kTestFrames * 2 - kDecoderDelay, decoded_buffer->frame_count());
  ASSERT_FLOAT_EQ(kDecoderDelay * kDataStep,
                  ExtractDecodedData(*decoded_buffer, 0));
}

TEST(AudioDiscardHelperTest, NegativeTimestampEmptyInitialBufferResets) {
  // Verifies that when an initial buffer with a negative timestamp yields no
  // decoded output (e.g. preroll dropped by the decoder), the timestamp helper
  // is reset so the dropped buffer does not anchor subsequent timestamps into
  // the negative.
  AudioDiscardHelper discard_helper(kSampleRate, 0, false);
  ASSERT_FALSE(discard_helper.initialized());

  const base::TimeDelta kNegativeTimestamp = -base::Milliseconds(10);
  const base::TimeDelta kDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kDuration);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kNegativeTimestamp, kDuration);

  // Buffer 0 produces no decoded output (e.g. dropped preroll). Since it
  // yielded no frames, ProcessBuffers resets the timestamp helper so this
  // dropped buffer does not anchor subsequent timestamps.
  ASSERT_FALSE(discard_helper.ProcessBuffers(time_info, nullptr));
  ASSERT_FALSE(discard_helper.initialized());

  // Buffer 1 carries the first decoded frames (starting at 0s). Output
  // timestamp is established by this buffer.
  time_info = CreateTimeInfo(base::TimeDelta(), kDuration);
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);
  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  ASSERT_TRUE(discard_helper.initialized());
  EXPECT_EQ(base::TimeDelta(), decoded_buffer->timestamp());
  EXPECT_EQ(kDuration, decoded_buffer->duration());
}

TEST(AudioDiscardHelperTest, NegativeTimestampInitialDiscardAdjustsTimestamp) {
  // Verifies that initial pre-skip discard on a negative starting timestamp
  // advances the initial timestamp.
  AudioDiscardHelper discard_helper(kSampleRate, 0, false);
  ASSERT_FALSE(discard_helper.initialized());

  const base::TimeDelta kNegativeTimestamp = -base::Milliseconds(5);
  const base::TimeDelta kDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kDuration);
  const int kDiscardFrames =
      discard_helper.TimeDeltaToFrames(-kNegativeTimestamp);

  discard_helper.Reset(kDiscardFrames);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kNegativeTimestamp, kDuration);
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);

  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  ASSERT_TRUE(discard_helper.initialized());
  EXPECT_EQ(base::TimeDelta(), decoded_buffer->timestamp());
  EXPECT_EQ(kDuration - (-kNegativeTimestamp), decoded_buffer->duration());
  EXPECT_EQ(kTestFrames - kDiscardFrames, decoded_buffer->frame_count());
}

TEST(AudioDiscardHelperTest,
     NegativeTimestampFrontDiscardPaddingAdjustsTimestamp) {
  // Verifies that front discard padding on a negative starting timestamp
  // advances the initial timestamp.
  AudioDiscardHelper discard_helper(kSampleRate, 0, false);
  ASSERT_FALSE(discard_helper.initialized());

  const base::TimeDelta kNegativeTimestamp = -base::Milliseconds(5);
  const base::TimeDelta kDuration = base::Milliseconds(10);
  const int kTestFrames = discard_helper.TimeDeltaToFrames(kDuration);

  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(kNegativeTimestamp, kDuration);
  time_info.discard_padding =
      std::make_pair(-kNegativeTimestamp, base::TimeDelta());
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(kTestFrames);

  ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
  ASSERT_TRUE(discard_helper.initialized());
  EXPECT_EQ(base::TimeDelta(), decoded_buffer->timestamp());
  EXPECT_EQ(kDuration - (-kNegativeTimestamp), decoded_buffer->duration());
}

// The tests below use frame counts directly, since the interesting cases are
// all about how discards line up with a decoder delay measured in frames.
static base::TimeDelta FramesToTime(int frames) {
  return AudioTimestampHelper::FramesToTime(frames, kSampleRate);
}

// Processes one buffer of `frames` frames with discard padding and returns the
// decoded buffer, or nullptr if ProcessBuffers() fails.
static scoped_refptr<AudioBuffer> Process(AudioDiscardHelper& discard_helper,
                                          base::TimeDelta timestamp,
                                          int frames,
                                          int front_discard = 0,
                                          int end_discard = 0) {
  AudioDiscardHelper::TimeInfo time_info =
      CreateTimeInfo(timestamp, FramesToTime(frames));
  time_info.discard_padding =
      std::make_pair(FramesToTime(front_discard), FramesToTime(end_discard));
  scoped_refptr<AudioBuffer> decoded_buffer = CreateDecodedBuffer(frames);
  return discard_helper.ProcessBuffers(time_info, decoded_buffer.get())
             ? decoded_buffer
             : nullptr;
}

// Processes one buffer of `frames` frames with no discard padding after a
// Reset(decoder_delay) so that later buffers start from a steady state, and
// returns the timestamp of the next buffer.
static base::TimeDelta PrimeDecoderDelay(AudioDiscardHelper& discard_helper,
                                         int decoder_delay,
                                         int frames) {
  discard_helper.Reset(decoder_delay);
  scoped_refptr<AudioBuffer> decoded_buffer =
      Process(discard_helper, base::TimeDelta(), frames);
  EXPECT_TRUE(decoded_buffer);
  EXPECT_EQ(frames - decoder_delay, decoded_buffer->frame_count());
  return FramesToTime(frames);
}

TEST(AudioDiscardHelperTest, FrontDiscardCarryoverLargerThanDecoderDelay) {
  // Makes sure a front discard which carries over more than `kDecoderDelay`
  // frames into the next buffer doesn't crash when that buffer also has a
  // front discard (https://crbug.com/573668356). The numbers match a WebM
  // Vorbis stream with CodecDelay 128 and negative DiscardPadding on two
  // consecutive blocks.
  constexpr int kDecoderDelay = 128;
  constexpr int kFramesA = 576;
  constexpr int kFrontDiscardA = kFramesA + 1;
  constexpr int kFramesB = 1024;
  constexpr int kFrontDiscardB = 1;

  AudioDiscardHelper discard_helper(kSampleRate, kDecoderDelay, false);
  base::TimeDelta timestamp =
      PrimeDecoderDelay(discard_helper, kDecoderDelay, kFramesB);
  // The primed buffer output kFramesB - kDecoderDelay frames.
  constexpr int kPrimedFrames = kFramesB - kDecoderDelay;

  // Buffer A asks to discard one frame more than it has. Only the frames past
  // the decoder delay can be trimmed, the rest carries over.
  scoped_refptr<AudioBuffer> decoded_buffer =
      Process(discard_helper, timestamp, kFramesA, kFrontDiscardA);
  ASSERT_TRUE(decoded_buffer);
  EXPECT_EQ(FramesToTime(kPrimedFrames), decoded_buffer->timestamp());
  EXPECT_EQ(kDecoderDelay, decoded_buffer->frame_count());

  // Buffer B gets the carried over discard (kDecoderDelay + 1 frames) on top
  // of the single frame it asks to discard itself.
  timestamp += FramesToTime(kFramesA);
  decoded_buffer = Process(discard_helper, timestamp, kFramesB, kFrontDiscardB);
  ASSERT_TRUE(decoded_buffer);
  constexpr int kCarryover = kFrontDiscardA - (kFramesA - kDecoderDelay);
  constexpr int kDiscardedB = kCarryover + kFrontDiscardB;
  EXPECT_EQ(FramesToTime(kPrimedFrames + kDecoderDelay),
            decoded_buffer->timestamp());
  EXPECT_EQ(kFramesB - kDiscardedB, decoded_buffer->frame_count());
  ASSERT_FLOAT_EQ(kDiscardedB * kDataStep,
                  ExtractDecodedData(*decoded_buffer, 0));
}

class AudioDiscardHelperDelayedEndDiscardTest : public ::testing::Test {
 protected:
  static constexpr int kDecoderDelay = 240;
  static constexpr int kFrames = 480;
  static constexpr int kDefaultEndDiscard = 100;
  static constexpr int kLargeCarryover = kDecoderDelay + 40;

  AudioDiscardHelperDelayedEndDiscardTest() { Prime(); }

  void Prime() {
    timestamp_ = PrimeDecoderDelay(discard_helper_, kDecoderDelay, kFrames);
  }

  scoped_refptr<AudioBuffer> ProcessNext(int frames = kFrames,
                                         int front_discard = 0,
                                         int end_discard = 0) {
    scoped_refptr<AudioBuffer> buffer = Process(
        discard_helper_, timestamp_, frames, front_discard, end_discard);
    timestamp_ += FramesToTime(frames);
    return buffer;
  }

  // Returns a front discard on a `kFrames` buffer that carries `carryover`
  // frames into the next buffer.
  static constexpr int FrontDiscardWithCarryover(int carryover) {
    return (kFrames - kDecoderDelay) + carryover;
  }

  AudioDiscardHelper discard_helper_{kSampleRate, kDecoderDelay, false};
  base::TimeDelta timestamp_;
};

TEST_F(AudioDiscardHelperDelayedEndDiscardTest,
       DroppedWhenCarryoverConsumesBuffer) {
  ASSERT_TRUE(ProcessNext(kFrames, FrontDiscardWithCarryover(kFrames),
                          kDefaultEndDiscard));
  EXPECT_FALSE(ProcessNext());

  // Next buffer must not receive the stale delayed end discard.
  auto buffer = ProcessNext();
  ASSERT_TRUE(buffer);
  EXPECT_EQ(kFrames, buffer->frame_count());
}

TEST_F(AudioDiscardHelperDelayedEndDiscardTest, ClearedOnReset) {
  ASSERT_TRUE(ProcessNext(kFrames, 0, kDefaultEndDiscard));

  discard_helper_.Reset(0);
  auto buffer = ProcessNext();
  ASSERT_TRUE(buffer);
  EXPECT_EQ(kFrames, buffer->frame_count());
}

TEST_F(AudioDiscardHelperDelayedEndDiscardTest,
       CarryoverWithLargeEndDiscardKeepsMax) {
  constexpr int kEndDiscardExcess = 60;
  constexpr int kEndDiscard = kDecoderDelay + kEndDiscardExcess;
  constexpr int kSmallCarryover = 100;

  for (int carryover : {kSmallCarryover, kLargeCarryover}) {
    SCOPED_TRACE(carryover);
    Prime();
    auto buffer_a =
        ProcessNext(kFrames, FrontDiscardWithCarryover(carryover), kEndDiscard);
    ASSERT_TRUE(buffer_a);
    EXPECT_EQ(kDecoderDelay - kEndDiscardExcess, buffer_a->frame_count());

    auto buffer_b = ProcessNext();
    ASSERT_TRUE(buffer_b);
    const int expected_discard = std::max(carryover, kDecoderDelay);
    EXPECT_EQ(kFrames - expected_discard, buffer_b->frame_count());
    EXPECT_FLOAT_EQ(expected_discard * kDataStep,
                    ExtractDecodedData(*buffer_b, 0));
  }
}

TEST_F(AudioDiscardHelperDelayedEndDiscardTest, AfterFrontDiscardCarryover) {
  constexpr int kCarryover = 80;
  ASSERT_TRUE(ProcessNext(kFrames, FrontDiscardWithCarryover(kCarryover),
                          kDefaultEndDiscard));

  // Carryover trims [0, kCarryover) and delayed end discard trims
  // [kDecoderDelay - kDefaultEndDiscard, kDecoderDelay).
  auto buffer = ProcessNext();
  ASSERT_TRUE(buffer);
  EXPECT_EQ(kFrames - kCarryover - kDefaultEndDiscard, buffer->frame_count());
  constexpr int kRemainingPrev =
      kDecoderDelay - kCarryover - kDefaultEndDiscard;
  EXPECT_FLOAT_EQ(kCarryover * kDataStep, ExtractDecodedData(*buffer, 0));
  EXPECT_FLOAT_EQ((kDecoderDelay - kDefaultEndDiscard - 1) * kDataStep,
                  ExtractDecodedData(*buffer, kRemainingPrev - 1));
  EXPECT_FLOAT_EQ(kDecoderDelay * kDataStep,
                  ExtractDecodedData(*buffer, kRemainingPrev));
}

TEST_F(AudioDiscardHelperDelayedEndDiscardTest,
       OverlappingFrontDiscardCarryover) {
  // Overlaps `kDefaultEndDiscard` in `kDecoderDelay`.
  constexpr int kCarryover = 180;
  ASSERT_TRUE(ProcessNext(kFrames, FrontDiscardWithCarryover(kCarryover),
                          kDefaultEndDiscard));

  // Union of both discards trims [0, kDecoderDelay).
  auto buffer = ProcessNext();
  ASSERT_TRUE(buffer);
  EXPECT_EQ(kFrames - kDecoderDelay, buffer->frame_count());
  EXPECT_FLOAT_EQ(kDecoderDelay * kDataStep, ExtractDecodedData(*buffer, 0));
}

TEST_F(AudioDiscardHelperDelayedEndDiscardTest, CarryoverExceedsDecoderDelay) {
  ASSERT_TRUE(ProcessNext(kFrames, FrontDiscardWithCarryover(kLargeCarryover),
                          kDefaultEndDiscard));

  // Carryover already removes past `kDecoderDelay`, so the delayed end discard
  // is a no-op and must be cleared rather than leaking to the next buffer.
  auto buffer = ProcessNext();
  ASSERT_TRUE(buffer);
  EXPECT_EQ(kFrames - kLargeCarryover, buffer->frame_count());
  EXPECT_FLOAT_EQ(kLargeCarryover * kDataStep, ExtractDecodedData(*buffer, 0));

  auto next_buffer = ProcessNext();
  ASSERT_TRUE(next_buffer);
  EXPECT_EQ(kFrames, next_buffer->frame_count());
}

TEST_F(AudioDiscardHelperDelayedEndDiscardTest, FollowedByFrontDiscard) {
  constexpr int kFrontDiscard = 60;
  ASSERT_TRUE(ProcessNext(kFrames, 0, kDefaultEndDiscard));

  // Delayed end discard trims
  // [kDecoderDelay - kDefaultEndDiscard, kDecoderDelay), and front discard
  // trims [kDecoderDelay, kDecoderDelay + kFrontDiscard).
  auto buffer = ProcessNext(kFrames, kFrontDiscard);
  ASSERT_TRUE(buffer);
  EXPECT_EQ(kFrames - kDefaultEndDiscard - kFrontDiscard,
            buffer->frame_count());
  constexpr int kRemainingPrev = kDecoderDelay - kDefaultEndDiscard;
  EXPECT_FLOAT_EQ(0.0f, ExtractDecodedData(*buffer, 0));
  EXPECT_FLOAT_EQ((kRemainingPrev - 1) * kDataStep,
                  ExtractDecodedData(*buffer, kRemainingPrev - 1));
  EXPECT_FLOAT_EQ((kDecoderDelay + kFrontDiscard) * kDataStep,
                  ExtractDecodedData(*buffer, kRemainingPrev));
}

TEST_F(AudioDiscardHelperDelayedEndDiscardTest, ConsumesRemainingBuffer) {
  constexpr int kCarryover = kDecoderDelay - kDefaultEndDiscard;
  ASSERT_TRUE(ProcessNext(kFrames, FrontDiscardWithCarryover(kCarryover),
                          kDefaultEndDiscard));

  // A flush-sized buffer is fully consumed by carryover + delayed end discard.
  EXPECT_FALSE(ProcessNext(kDecoderDelay));

  auto buffer = ProcessNext();
  ASSERT_TRUE(buffer);
  EXPECT_EQ(FramesToTime(kFrames), buffer->timestamp());
  EXPECT_EQ(kFrames, buffer->frame_count());
  EXPECT_FLOAT_EQ(0.0f, ExtractDecodedData(*buffer, 0));
}

TEST_F(AudioDiscardHelperDelayedEndDiscardTest, ShortBuffer) {
  constexpr int kShortFrames = 200;
  ASSERT_TRUE(ProcessNext(kFrames, 0, kDefaultEndDiscard));

  // Delayed discard covers
  // [kDecoderDelay - kDefaultEndDiscard, kDecoderDelay), clamped to
  // `kShortFrames`.
  auto buffer = ProcessNext(kShortFrames);
  ASSERT_TRUE(buffer);
  constexpr int kExpectedFrames = kDecoderDelay - kDefaultEndDiscard;
  EXPECT_EQ(kExpectedFrames, buffer->frame_count());
  EXPECT_FLOAT_EQ(0.0f, ExtractDecodedData(*buffer, 0));
  EXPECT_FLOAT_EQ((kExpectedFrames - 1) * kDataStep,
                  ExtractDecodedData(*buffer, kExpectedFrames - 1));
}

TEST_F(AudioDiscardHelperDelayedEndDiscardTest,
       ShortBufferBeforeDelayedDiscard) {
  constexpr int kShortFrames = 100;
  ASSERT_TRUE(ProcessNext(kFrames, 0, kDefaultEndDiscard));

  // Buffer ends before `kDecoderDelay - kDefaultEndDiscard`, so nothing is
  // trimmed and `delayed_end_discard_` is cleared without leaking.
  auto buffer = ProcessNext(kShortFrames);
  ASSERT_TRUE(buffer);
  EXPECT_EQ(kShortFrames, buffer->frame_count());
  EXPECT_FLOAT_EQ(0.0f, ExtractDecodedData(*buffer, 0));
  EXPECT_FLOAT_EQ((kShortFrames - 1) * kDataStep,
                  ExtractDecodedData(*buffer, kShortFrames - 1));

  auto next_buffer = ProcessNext();
  ASSERT_TRUE(next_buffer);
  EXPECT_EQ(kFrames, next_buffer->frame_count());
}

TEST(AudioDiscardHelperTest, TimeInfoQueue) {
  AudioDiscardHelper::TimeInfoQueue queue;

  // Empty queue returns the output's own timestamp/duration without discard.
  {
    const auto info =
        queue.Take(base::Milliseconds(10), base::Milliseconds(20));
    EXPECT_EQ(info.timestamp, base::Milliseconds(10));
    EXPECT_EQ(info.duration, base::Milliseconds(20));
    EXPECT_EQ(info.discard_padding, std::nullopt);
  }

  // Skipped initial non-negative preroll packets (e.g. Opus seek preroll
  // dropped via csd-2) are dropped directly.
  {
    const DecoderBufferSideData::DiscardPadding padding = {
        base::TimeDelta(), base::Milliseconds(3)};
    queue.Push(
        {base::Milliseconds(9920), base::Milliseconds(20), std::nullopt});
    queue.Push(
        {base::Milliseconds(9940), base::Milliseconds(20), std::nullopt});
    queue.Push({base::Milliseconds(10000), base::Milliseconds(20), padding});

    const auto info =
        queue.Take(base::Milliseconds(10000), base::Milliseconds(20));
    EXPECT_EQ(info.timestamp, base::Milliseconds(10000));
    EXPECT_EQ(info.discard_padding, padding);
    EXPECT_TRUE(queue.empty());
  }

  // Non-monotonic timestamp reset with a dropped packet before the reset.
  {
    queue.Clear();
    queue.Push(
        {base::Milliseconds(10000), base::Milliseconds(20), std::nullopt});
    queue.Push({base::Milliseconds(0), base::Milliseconds(20), std::nullopt});
    queue.Push({base::Milliseconds(20), base::Milliseconds(20), std::nullopt});

    const auto info = queue.Take(base::Milliseconds(0), base::Milliseconds(20));
    EXPECT_EQ(info.timestamp, base::Milliseconds(0));
    ASSERT_EQ(queue.size(), 1u);
    EXPECT_EQ(queue.front().timestamp, base::Milliseconds(20));
  }

  // Split outputs carrying the previous packet's PTS or a midpoint PTS do not
  // consume the next queued packet's discard metadata.
  {
    queue.Clear();
    const DecoderBufferSideData::DiscardPadding next_padding = {
        base::Milliseconds(1), base::Milliseconds(2)};
    queue.Push({base::Milliseconds(0), base::Milliseconds(20), std::nullopt});
    queue.Push({base::Milliseconds(20), base::Milliseconds(20), next_padding});

    const auto first =
        queue.Take(base::Milliseconds(0), base::Milliseconds(10));
    EXPECT_EQ(first.timestamp, base::Milliseconds(0));

    const auto split_same_pts =
        queue.Take(base::Milliseconds(0), base::Milliseconds(10));
    EXPECT_EQ(split_same_pts.timestamp, base::Milliseconds(0));
    EXPECT_EQ(split_same_pts.discard_padding, std::nullopt);
    EXPECT_EQ(queue.size(), 1u);

    const auto split_mid_pts =
        queue.Take(base::Milliseconds(10), base::Milliseconds(10));
    EXPECT_EQ(split_mid_pts.timestamp, base::Milliseconds(10));
    EXPECT_EQ(split_mid_pts.discard_padding, std::nullopt);
    EXPECT_EQ(queue.size(), 1u);

    const auto second =
        queue.Take(base::Milliseconds(20), base::Milliseconds(20));
    EXPECT_EQ(second.timestamp, base::Milliseconds(20));
    EXPECT_EQ(second.discard_padding, next_padding);
    EXPECT_TRUE(queue.empty());
  }

  // 1us truncated AAC output timestamps match the queued entry (and a split
  // output repeating that truncated PTS stays classified as a split output).
  {
    queue.Clear();
    const DecoderBufferSideData::DiscardPadding end_padding = {
        base::TimeDelta(), base::Microseconds(500)};
    queue.Push(
        {base::Microseconds(0), base::Microseconds(23220), std::nullopt});
    queue.Push(
        {base::Microseconds(23220), base::Microseconds(23220), std::nullopt});
    queue.Push(
        {base::Microseconds(46440), base::Microseconds(23220), end_padding});

    EXPECT_EQ(
        queue.Take(base::Microseconds(0), base::Microseconds(23219)).timestamp,
        base::Microseconds(0));
    EXPECT_EQ(queue.Take(base::Microseconds(23219), base::Microseconds(11609))
                  .timestamp,
              base::Microseconds(23220));
    const auto split =
        queue.Take(base::Microseconds(23219), base::Microseconds(11610));
    EXPECT_EQ(split.discard_padding, std::nullopt);
    EXPECT_EQ(queue.size(), 1u);

    const auto last =
        queue.Take(base::Microseconds(46439), base::Microseconds(23219));
    EXPECT_EQ(last.timestamp, base::Microseconds(46440));
    EXPECT_EQ(last.discard_padding, end_padding);
    EXPECT_TRUE(queue.empty());
  }

  // Slightly early 1ms-quantized timestamps (midpoint >= next queued PTS) fall
  // through to FIFO pop instead of misclassifying as split outputs.
  {
    queue.Clear();
    const DecoderBufferSideData::DiscardPadding end_padding = {
        base::TimeDelta(), base::Milliseconds(4)};
    queue.Push({base::Milliseconds(0), base::Milliseconds(20), std::nullopt});
    queue.Push({base::Milliseconds(20), base::Milliseconds(20), end_padding});

    EXPECT_EQ(
        queue.Take(base::Milliseconds(0), base::Milliseconds(20)).timestamp,
        base::Milliseconds(0));
    const auto second =
        queue.Take(base::Milliseconds(19), base::Milliseconds(20));
    EXPECT_EQ(second.timestamp, base::Milliseconds(20));
    EXPECT_EQ(second.discard_padding, end_padding);
    EXPECT_TRUE(queue.empty());
  }

  // Rewritten smaller timestamps (e.g. reset to 0 after a seek) drain via FIFO.
  {
    queue.Clear();
    const DecoderBufferSideData::DiscardPadding end_padding = {
        base::TimeDelta(), base::Milliseconds(5)};
    queue.Push(
        {base::Milliseconds(5000), base::Milliseconds(20), std::nullopt});
    queue.Push({base::Milliseconds(5020), base::Milliseconds(20), end_padding});

    const auto first =
        queue.Take(base::Milliseconds(0), base::Milliseconds(20));
    EXPECT_EQ(first.timestamp, base::Milliseconds(5000));
    const auto second =
        queue.Take(base::Milliseconds(20), base::Milliseconds(20));
    EXPECT_EQ(second.timestamp, base::Milliseconds(5020));
    EXPECT_EQ(second.discard_padding, end_padding);
    EXPECT_TRUE(queue.empty());
  }

  // Missing or infinite output/queued timestamps fall back to FIFO without
  // crashing in `TimeDelta::operator-`.
  {
    queue.Clear();
    const DecoderBufferSideData::DiscardPadding end_padding = {
        base::TimeDelta(), base::Milliseconds(2)};
    queue.Push({base::Milliseconds(0), base::Milliseconds(20), std::nullopt});
    queue.Push({kInfiniteDuration, base::Milliseconds(20), end_padding});

    const auto first = queue.Take(kNoTimestamp, base::Milliseconds(20));
    EXPECT_EQ(first.timestamp, base::Milliseconds(0));
    const auto second = queue.Take(kInfiniteDuration, base::Milliseconds(20));
    EXPECT_EQ(second.timestamp, kInfiniteDuration);
    EXPECT_EQ(second.discard_padding, end_padding);
    EXPECT_TRUE(queue.empty());

    // Finite output against an infinite queued entry also avoids operator-.
    queue.Push({kInfiniteDuration, base::Milliseconds(20), std::nullopt});
    const auto third =
        queue.Take(base::Milliseconds(40), base::Milliseconds(20));
    EXPECT_EQ(third.timestamp, kInfiniteDuration);
    EXPECT_TRUE(queue.empty());
  }

  // Queue cap drops the oldest entries once `kMaxSize` is reached.
  {
    queue.Clear();
    constexpr size_t kOverflow = 10;
    for (size_t i = 0;
         i < AudioDiscardHelper::TimeInfoQueue::kMaxSize + kOverflow; ++i) {
      queue.Push({base::Milliseconds(static_cast<int64_t>(i)),
                  base::Milliseconds(1), std::nullopt});
    }
    EXPECT_EQ(queue.size(), AudioDiscardHelper::TimeInfoQueue::kMaxSize);
    EXPECT_EQ(queue.front().timestamp, base::Milliseconds(kOverflow));
  }
}

TEST(AudioDiscardHelperTest, CompleteDiscardWithDecoderDelayInvalidDuration) {
  constexpr size_t kTestFrames = 512;
  constexpr size_t kDecoderDelay = 128;
  AudioDiscardHelper discard_helper(kSampleRate, kDecoderDelay, false);

  for (base::TimeDelta invalid_duration :
       {kNoTimestamp, base::TimeDelta(), base::Milliseconds(-10),
        kInfiniteDuration}) {
    discard_helper.Reset(0);
    AudioDiscardHelper::TimeInfo time_info =
        CreateTimeInfo(base::TimeDelta(), invalid_duration);
    time_info.discard_padding =
        std::make_pair(kInfiniteDuration, base::TimeDelta());
    scoped_refptr<AudioBuffer> decoded_buffer =
        CreateDecodedBuffer(kTestFrames);
    // Falls back to discarding all remaining frames in `decoded_buffer` (from
    // `decoder_delay_` onward) without crashing on `TimeDeltaToFrames()`.
    ASSERT_TRUE(discard_helper.ProcessBuffers(time_info, decoded_buffer.get()));
    EXPECT_EQ(kDecoderDelay,
              static_cast<size_t>(decoded_buffer->frame_count()));
  }
}

}  // namespace media
