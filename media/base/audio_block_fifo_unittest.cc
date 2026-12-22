// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/audio_block_fifo.h"

#include <stdint.h>

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <vector>

#include "base/test/gtest_util.h"
#include "base/time/time.h"
#include "media/base/sample_format.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {
constexpr int kChannels = 2;
}  // namespace

namespace media {

class AudioBlockFifoTest : public testing::Test {
 public:
  AudioBlockFifoTest() = default;

  AudioBlockFifoTest(const AudioBlockFifoTest&) = delete;
  AudioBlockFifoTest& operator=(const AudioBlockFifoTest&) = delete;

  ~AudioBlockFifoTest() override = default;

  void PushAndVerify(AudioBlockFifo* fifo,
                     int frames_to_push,
                     int block_frames,
                     int max_frames,
                     SampleFormat format = kSampleFormatS16) {
    int filled_frames = max_frames - fifo->GetUnfilledFrames();
    while (filled_frames + frames_to_push <= max_frames) {
      Push(fifo, frames_to_push, kChannels, format);
      filled_frames += frames_to_push;
      EXPECT_EQ(max_frames - filled_frames, fifo->GetUnfilledFrames());
      EXPECT_EQ(static_cast<int>(filled_frames / block_frames),
                fifo->available_blocks());
    }
  }

  void Push(AudioBlockFifo* fifo,
            int frames_to_push,
            int channels,
            SampleFormat format = kSampleFormatS16,
            uint8_t fill_value = 1) {
    DCHECK_LE(frames_to_push, fifo->GetUnfilledFrames());
    const size_t data_byte_size =
        SampleFormatToBytesPerChannel(format) * channels * frames_to_push;
    auto data = base::HeapArray<uint8_t>::Uninit(data_byte_size);
    std::ranges::fill(data, fill_value);
    fifo->Push(data, frames_to_push, format);
  }

  void ConsumeAndVerify(AudioBlockFifo* fifo,
                        int expected_unfilled_frames,
                        int expected_available_blocks) {
    const AudioBus* bus = fifo->Consume();
    EXPECT_EQ(fifo->GetUnfilledFrames(), expected_unfilled_frames);
    EXPECT_EQ(fifo->available_blocks(), expected_available_blocks);

    // Verify the audio data is not 0.
    for (auto channel : bus->AllChannels()) {
      EXPECT_GT(channel[0], 0.0f);
      EXPECT_GT(channel[bus->frames() - 1], 0.0f);
    }
  }

  bool AreAllAllocatedBlocksZeroed(const AudioBlockFifo& fifo) const {
    return std::ranges::all_of(fifo.audio_blocks_, [](const auto& block) {
      return block->AreFramesZero();
    });
  }
};

// Verify that construction works as intended.
TEST_F(AudioBlockFifoTest, Construct) {
  const int frames = 128;
  const int blocks = 4;
  AudioBlockFifo fifo(kChannels, frames, blocks);
  EXPECT_EQ(0, fifo.available_blocks());
  EXPECT_EQ(frames * blocks, fifo.GetUnfilledFrames());
}

// Pushes audio bus objects to/from a FIFO up to different degrees.
TEST_F(AudioBlockFifoTest, Push) {
  const int frames = 128;
  const int blocks = 2;
  AudioBlockFifo fifo(kChannels, frames, blocks);

  // Push frames / 2 of data until FIFO is full.
  PushAndVerify(&fifo, frames / 2, frames, frames * blocks);
  fifo.Clear();

  // Push frames of data until FIFO is full.
  PushAndVerify(&fifo, frames, frames, frames * blocks);
  fifo.Clear();

  // Push 1.5 * frames of data.
  PushAndVerify(&fifo, frames * 1.5, frames, frames * blocks);
  fifo.Clear();
}

// Pushes audio bus objects to/from a FIFO up to different degrees, testing the
// SampleFormat push method. Test all valid SampleFormats.
TEST_F(AudioBlockFifoTest, SampleFormatPush) {
  constexpr int kFrames = 128;
  constexpr int kBlocks = 2;
  constexpr int kMaxFrames = kFrames * kBlocks;
  AudioBlockFifo fifo(kChannels, kFrames, kBlocks);

  constexpr auto arr = std::to_array<SampleFormat>(
      {kSampleFormatF32, kSampleFormatS32, kSampleFormatS16, kSampleFormatU8});

  for (SampleFormat format : arr) {
    // Push frames / 2 of data until FIFO is full.
    PushAndVerify(&fifo, kFrames / 2, kFrames, kMaxFrames, format);
    fifo.Clear();
    // Push frames of data until FIFO is full.
    PushAndVerify(&fifo, kFrames, kFrames, kMaxFrames, format);
    fifo.Clear();
    // Push 1.5 * frames of data.
    PushAndVerify(&fifo, kFrames * 1.5, kFrames, kMaxFrames, format);
    fifo.Clear();
  }
}

// Perform a sequence of Push/Consume calls to different degrees, and verify
// things are correct.
TEST_F(AudioBlockFifoTest, PushAndConsume) {
  const int frames = 441;
  const int blocks = 4;
  AudioBlockFifo fifo(kChannels, frames, blocks);
  PushAndVerify(&fifo, frames, frames, frames * blocks);
  EXPECT_TRUE(fifo.GetUnfilledFrames() == 0);
  EXPECT_TRUE(fifo.available_blocks() == blocks);

  // Consume 1 block of data.
  const AudioBus* bus = fifo.Consume();
  EXPECT_TRUE(kChannels == bus->channels());
  EXPECT_TRUE(frames == bus->frames());
  EXPECT_TRUE(fifo.available_blocks() == (blocks - 1));
  EXPECT_TRUE(fifo.GetUnfilledFrames() == frames);

  // Fill it up again.
  PushAndVerify(&fifo, frames, frames, frames * blocks);
  EXPECT_TRUE(fifo.GetUnfilledFrames() == 0);
  EXPECT_TRUE(fifo.available_blocks() == blocks);

  // Consume all blocks of data.
  for (int i = 1; i <= blocks; ++i) {
    bus = fifo.Consume();
    EXPECT_TRUE(kChannels == bus->channels());
    EXPECT_TRUE(frames == bus->frames());
    EXPECT_TRUE(fifo.GetUnfilledFrames() == frames * i);
    EXPECT_TRUE(fifo.available_blocks() == (blocks - i));
  }
  EXPECT_TRUE(fifo.GetUnfilledFrames() == frames * blocks);
  EXPECT_TRUE(fifo.available_blocks() == 0);

  fifo.Clear();
  int new_push_frames = 128;
  // Change the input frame and try to fill up the FIFO.
  PushAndVerify(&fifo, new_push_frames, frames, frames * blocks);
  EXPECT_TRUE(fifo.GetUnfilledFrames() != 0);
  EXPECT_TRUE(fifo.available_blocks() == blocks - 1);

  // Consume all the existing filled blocks of data.
  while (fifo.available_blocks()) {
    bus = fifo.Consume();
    EXPECT_TRUE(kChannels == bus->channels());
    EXPECT_TRUE(frames == bus->frames());
  }

  // Since one block of FIFO has not been completely filled up, there should
  // be remaining frames.
  const int number_of_push =
      static_cast<int>(frames * blocks / new_push_frames);
  const int remain_frames = frames * blocks - fifo.GetUnfilledFrames();
  EXPECT_EQ(number_of_push * new_push_frames - frames * (blocks - 1),
            remain_frames);

  // Completely fill up the buffer again.
  new_push_frames = frames * blocks - remain_frames;
  PushAndVerify(&fifo, new_push_frames, frames, frames * blocks);
  EXPECT_TRUE(fifo.GetUnfilledFrames() == 0);
  EXPECT_TRUE(fifo.available_blocks() == blocks);
}

// Perform a sequence of Push/Consume calls to a 1 block FIFO.
TEST_F(AudioBlockFifoTest, PushAndConsumeOneBlockFifo) {
  static constexpr int frames = 441;
  static constexpr int blocks = 1;
  AudioBlockFifo fifo(kChannels, frames, blocks);
  PushAndVerify(&fifo, frames, frames, frames * blocks);
  EXPECT_TRUE(fifo.GetUnfilledFrames() == 0);
  EXPECT_TRUE(fifo.available_blocks() == blocks);

  // Consume 1 block of data.
  const AudioBus* bus = fifo.Consume();
  EXPECT_TRUE(kChannels == bus->channels());
  EXPECT_TRUE(frames == bus->frames());
  EXPECT_TRUE(fifo.available_blocks() == 0);
  EXPECT_TRUE(fifo.GetUnfilledFrames() == frames);
}

TEST_F(AudioBlockFifoTest, PushAndConsumeSilence) {
  static constexpr int frames = 441;
  static constexpr int blocks = 2;
  AudioBlockFifo fifo(kChannels, frames, blocks);
  // First push non-zero data.
  Push(&fifo, frames, kChannels);
  // Then push silence.
  fifo.PushSilence(frames);
  EXPECT_TRUE(fifo.GetUnfilledFrames() == 0);
  EXPECT_TRUE(fifo.available_blocks() == blocks);

  // Consume two blocks of data. The first should not be zero, but the second
  // should be.
  EXPECT_FALSE(fifo.Consume()->AreFramesZero());
  EXPECT_TRUE(fifo.Consume()->AreFramesZero());
}

// Dynamically increase the capacity of FIFO and verify buffers are correct.
TEST_F(AudioBlockFifoTest, DynamicallyIncreaseCapacity) {
  // Create a FIFO with default blocks of buffers.
  const int frames = 441;
  const int default_blocks = 2;
  AudioBlockFifo fifo(kChannels, frames, default_blocks);
  Push(&fifo, frames, kChannels);
  int expected_unfilled_frames = frames;
  int expected_available_blocks = 1;
  EXPECT_EQ(expected_unfilled_frames, fifo.GetUnfilledFrames());
  EXPECT_EQ(expected_available_blocks, fifo.available_blocks());

  // Increase the capacity dynamically for the first time.
  const int new_blocks_1 = 3;
  fifo.IncreaseCapacity(new_blocks_1);
  expected_unfilled_frames += new_blocks_1 * frames;
  EXPECT_EQ(fifo.GetUnfilledFrames(), expected_unfilled_frames);
  EXPECT_EQ(fifo.available_blocks(), expected_available_blocks);

  // Verify the previous buffer is not affected by the dynamic capacity
  // increment.
  expected_unfilled_frames += frames;
  expected_available_blocks -= 1;
  ConsumeAndVerify(&fifo, expected_unfilled_frames, expected_available_blocks);

  // Fill another |new_blocks_1 + 0.5| blocks of data to the FIFO.
  const int frames_to_push = static_cast<int>((new_blocks_1 + 0.5) * frames);
  int max_frames = frames * (default_blocks + new_blocks_1);
  Push(&fifo, frames_to_push, kChannels);
  expected_unfilled_frames = max_frames - frames_to_push;
  expected_available_blocks = new_blocks_1;
  EXPECT_EQ(fifo.GetUnfilledFrames(), expected_unfilled_frames);
  EXPECT_EQ(fifo.available_blocks(), expected_available_blocks);

  // Increase the capacity dynamically for the second time.
  const int new_blocks_2 = 2;
  fifo.IncreaseCapacity(new_blocks_2);
  max_frames += new_blocks_2 * frames;
  expected_unfilled_frames += new_blocks_2 * frames;
  EXPECT_EQ(fifo.GetUnfilledFrames(), expected_unfilled_frames);
  EXPECT_EQ(fifo.available_blocks(), expected_available_blocks);

  // Verify the previous buffers are not affected by the dynamic capacity
  // increment.
  while (fifo.available_blocks()) {
    expected_unfilled_frames += frames;
    expected_available_blocks -= 1;
    ConsumeAndVerify(&fifo, expected_unfilled_frames,
                     expected_available_blocks);
  }

  // Fill up one block of buffer and consume it, FIFO should then be empty.
  const int available_frames = max_frames - expected_unfilled_frames;
  Push(&fifo, frames - available_frames, kChannels);
  ConsumeAndVerify(&fifo, max_frames, 0);
}

TEST_F(AudioBlockFifoTest, IncreaseCapacityWhenFull) {
  constexpr int kFrames = 4;
  constexpr int kOriginalBlocks = 2;
  AudioBlockFifo fifo(kChannels, kFrames, kOriginalBlocks);

  // Using U8 format allows exact float representations:
  // - U8 value 64 maps to -0.5f.
  // - U8 value 96 maps to -0.25f.
  constexpr float kOriginalValue = -0.5f;
  constexpr float kAdditionalValue = -0.25f;

  // Fill the FIFO.
  Push(&fifo, kFrames, kChannels, kSampleFormatU8, 64);
  Push(&fifo, kFrames, kChannels, kSampleFormatU8, 64);
  EXPECT_EQ(0, fifo.GetUnfilledFrames());
  EXPECT_EQ(kOriginalBlocks, fifo.available_blocks());

  // Increase capacity.
  fifo.IncreaseCapacity(1);
  EXPECT_EQ(kFrames, fifo.GetUnfilledFrames());
  EXPECT_EQ(kOriginalBlocks, fifo.available_blocks());

  // Push another block.
  Push(&fifo, kFrames, kChannels, kSampleFormatU8, 96);

  EXPECT_EQ(0, fifo.GetUnfilledFrames());
  EXPECT_EQ(kOriginalBlocks + 1, fifo.available_blocks());

  auto verify_bus = [](const AudioBus* bus, float expected_value) {
    for (auto channel : bus->AllChannels()) {
      for (float sample : channel) {
        EXPECT_NEAR(sample, expected_value, 0.0001);
      }
    }
  };

  // Consume and verify.
  verify_bus(fifo.Consume(), kOriginalValue);
  verify_bus(fifo.Consume(), kOriginalValue);
  verify_bus(fifo.Consume(), kAdditionalValue);
}

// `AudioBus::Create()` allocates uninitialized memory (`base::AlignedUninit`),
// so `AudioBlockFifo` must explicitly zero newly allocated blocks to avoid
// exposing uninitialized heap data if an unwritten block is ever read.
TEST_F(AudioBlockFifoTest, BlocksAreZeroInitialized) {
  constexpr int kFrames = 128;
  constexpr int kBlocks = 4;

  // Populate the allocator cache with non-zero float buffers of the same size
  // before constructing the FIFO.
  {
    std::vector<std::unique_ptr<AudioBus>> dirty_buses;
    for (int i = 0; i < 8; ++i) {
      auto bus = AudioBus::Create(kChannels, kFrames);
      for (auto channel : bus->AllChannels()) {
        std::ranges::fill(channel, 0.75f);
      }
      dirty_buses.push_back(std::move(bus));
    }
  }

  AudioBlockFifo fifo(kChannels, kFrames, kBlocks);
  EXPECT_TRUE(AreAllAllocatedBlocksZeroed(fifo));

  fifo.IncreaseCapacity(2);
  EXPECT_TRUE(AreAllAllocatedBlocksZeroed(fifo));
}

TEST_F(AudioBlockFifoTest, InvalidOperationsCrash) {
  AudioBlockFifo fifo(kChannels, /*frames=*/128, /*blocks=*/2);
  EXPECT_CHECK_DEATH(fifo.Consume());
  EXPECT_CHECK_DEATH(fifo.IncreaseCapacity(0));
}

}  // namespace media
