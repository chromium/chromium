// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/platform/web_audio_bus.h"

#include <limits>

#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/gtest_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/audio/audio_bus.h"

namespace blink {

using testing::Each;
using testing::ElementsAre;

TEST(WebAudioBusTest, DefaultStateIsEmpty) {
  WebAudioBus bus;
  EXPECT_EQ(bus.NumberOfChannels(), 0u);
  EXPECT_EQ(bus.length(), 0u);
  EXPECT_EQ(bus.SampleRate(), 0.0);
  EXPECT_TRUE(bus.ChannelData(0).empty());

  // Resetting an uninitialized bus is a safe no-op.
  bus.Reset();
  EXPECT_EQ(bus.NumberOfChannels(), 0u);
  EXPECT_EQ(bus.length(), 0u);
  EXPECT_EQ(bus.SampleRate(), 0.0);
}

TEST(WebAudioBusTest, TryInitializeAndChannelData) {
  WebAudioBus bus;
  ASSERT_TRUE(bus.TryInitialize(/*number_of_channels=*/2, /*length=*/4,
                                /*sample_rate=*/48000.0));
  EXPECT_EQ(bus.NumberOfChannels(), 2u);
  EXPECT_EQ(bus.length(), 4u);
  EXPECT_EQ(bus.SampleRate(), 48000.0);

  base::span<float> left = bus.ChannelData(0);
  base::span<float> right = bus.ChannelData(1);
  ASSERT_EQ(left.size(), 4u);
  ASSERT_EQ(right.size(), 4u);
  EXPECT_NE(left.data(), right.data());
  EXPECT_THAT(left, Each(0.0f));
  EXPECT_THAT(right, Each(0.0f));

  left[0] = 0.25f;
  left[3] = 0.5f;
  right[1] = -0.75f;
  EXPECT_THAT(bus.ChannelData(0), ElementsAre(0.25f, 0.0f, 0.0f, 0.5f));
  EXPECT_THAT(bus.ChannelData(1), ElementsAre(0.0f, -0.75f, 0.0f, 0.0f));
}

TEST(WebAudioBusTest, TryInitializeZeroLength) {
  WebAudioBus bus;
  ASSERT_TRUE(bus.TryInitialize(/*number_of_channels=*/2, /*length=*/0,
                                /*sample_rate=*/44100.0));
  EXPECT_EQ(bus.NumberOfChannels(), 2u);
  EXPECT_EQ(bus.length(), 0u);
  EXPECT_EQ(bus.SampleRate(), 44100.0);
  EXPECT_TRUE(bus.ChannelData(0).empty());
  EXPECT_TRUE(bus.ChannelData(1).empty());
}

TEST(WebAudioBusTest, SafeCast) {
  WebAudioBus bus;
  // Requesting a length that is out of bounds for wtf_size_t (uint32_t).
  // TryInitialize should return false instead of crashing.
  // Use a value that is large but doesn't truncate to 0 on 32-bit systems.
  EXPECT_FALSE(
      bus.TryInitialize(2, std::numeric_limits<size_t>::max(), 44100.0));
  EXPECT_EQ(bus.NumberOfChannels(), 0u);
  EXPECT_EQ(bus.length(), 0u);
  EXPECT_EQ(bus.SampleRate(), 0.0);
}

TEST(WebAudioBusTest, TryInitializeTooManyChannelsFails) {
  WebAudioBus bus;
  EXPECT_FALSE(bus.TryInitialize(/*number_of_channels=*/33, /*length=*/128,
                                 /*sample_rate=*/48000.0));
  EXPECT_EQ(bus.NumberOfChannels(), 0u);
  EXPECT_EQ(bus.length(), 0u);
  EXPECT_EQ(bus.SampleRate(), 0.0);
}

TEST(WebAudioBusTest, FailedReinitializePreservesExistingBus) {
  WebAudioBus bus;
  ASSERT_TRUE(bus.TryInitialize(/*number_of_channels=*/1, /*length=*/4,
                                /*sample_rate=*/44100.0));
  bus.ChannelData(0)[2] = 0.5f;

  EXPECT_FALSE(bus.TryInitialize(/*number_of_channels=*/33, /*length=*/64,
                                 /*sample_rate=*/48000.0));
  EXPECT_FALSE(
      bus.TryInitialize(2, std::numeric_limits<size_t>::max(), 48000.0));

  EXPECT_EQ(bus.NumberOfChannels(), 1u);
  EXPECT_EQ(bus.length(), 4u);
  EXPECT_EQ(bus.SampleRate(), 44100.0);
  EXPECT_THAT(bus.ChannelData(0), ElementsAre(0.0f, 0.0f, 0.5f, 0.0f));
}

TEST(WebAudioBusTest, ResetDoesNotDangle) {
  WebAudioBus bus;
  ASSERT_TRUE(bus.TryInitialize(/*number_of_channels=*/2, /*length=*/128,
                                /*sample_rate=*/48000.0));
  bus.ChannelData(0)[0] = 1.0f;

  bus.Reset();
  EXPECT_EQ(bus.NumberOfChannels(), 0u);
  EXPECT_EQ(bus.length(), 0u);
  EXPECT_EQ(bus.SampleRate(), 0.0);
  EXPECT_TRUE(bus.ChannelData(0).empty());

  // Repeated Reset() is a no-op and the bus can be initialized again.
  bus.Reset();
  ASSERT_TRUE(bus.TryInitialize(/*number_of_channels=*/1, /*length=*/16,
                                /*sample_rate=*/24000.0));
  EXPECT_EQ(bus.NumberOfChannels(), 1u);
  EXPECT_EQ(bus.length(), 16u);
  EXPECT_EQ(bus.SampleRate(), 24000.0);
  EXPECT_THAT(bus.ChannelData(0), Each(0.0f));
}

TEST(WebAudioBusTest, ReinitializeDoesNotDangle) {
  WebAudioBus bus;
  ASSERT_TRUE(bus.TryInitialize(/*number_of_channels=*/1, /*length=*/64,
                                /*sample_rate=*/44100.0));
  bus.ChannelData(0)[0] = 0.5f;

  ASSERT_TRUE(bus.TryInitialize(/*number_of_channels=*/2, /*length=*/256,
                                /*sample_rate=*/48000.0));
  EXPECT_EQ(bus.NumberOfChannels(), 2u);
  EXPECT_EQ(bus.length(), 256u);
  EXPECT_EQ(bus.SampleRate(), 48000.0);
  EXPECT_THAT(bus.ChannelData(0), Each(0.0f));
  EXPECT_THAT(bus.ChannelData(1), Each(0.0f));
}

TEST(WebAudioBusTest, ResizeSmallerPreservesPrefixSamples) {
  WebAudioBus bus;
  ASSERT_TRUE(bus.TryInitialize(/*number_of_channels=*/2, /*length=*/6,
                                /*sample_rate=*/48000.0));
  for (size_t i = 0; i < 6; ++i) {
    bus.ChannelData(0)[i] = static_cast<float>(i + 1);
    bus.ChannelData(1)[i] = -static_cast<float>(i + 1);
  }

  bus.ResizeSmaller(6);
  EXPECT_EQ(bus.length(), 6u);

  bus.ResizeSmaller(3);
  EXPECT_EQ(bus.length(), 3u);
  EXPECT_THAT(bus.ChannelData(0), ElementsAre(1.0f, 2.0f, 3.0f));
  EXPECT_THAT(bus.ChannelData(1), ElementsAre(-1.0f, -2.0f, -3.0f));

  bus.ResizeSmaller(0);
  EXPECT_EQ(bus.length(), 0u);
  EXPECT_TRUE(bus.ChannelData(0).empty());
  EXPECT_TRUE(bus.ChannelData(1).empty());
}

TEST(WebAudioBusTest, ReleaseTransfersOwnershipAndClearsBus) {
  WebAudioBus web_bus;
  ASSERT_TRUE(web_bus.TryInitialize(/*number_of_channels=*/2, /*length=*/3,
                                    /*sample_rate=*/48000.0));
  web_bus.ChannelData(0)[0] = 0.25f;
  web_bus.ChannelData(0)[2] = 0.75f;
  web_bus.ChannelData(1)[1] = -0.5f;

  scoped_refptr<AudioBus> audio_bus = web_bus.Release();
  ASSERT_NE(audio_bus, nullptr);

  // The WebAudioBus is now empty and safe to reset/destroy without affecting
  // the released AudioBus.
  EXPECT_EQ(web_bus.NumberOfChannels(), 0u);
  EXPECT_EQ(web_bus.length(), 0u);
  EXPECT_EQ(web_bus.SampleRate(), 0.0);
  EXPECT_TRUE(web_bus.ChannelData(0).empty());
  web_bus.Reset();

  EXPECT_EQ(audio_bus->NumberOfChannels(), 2u);
  EXPECT_EQ(audio_bus->length(), 3u);
  EXPECT_EQ(audio_bus->SampleRate(), 48000.0f);
  EXPECT_THAT(audio_bus->Channel(0)->Span(), ElementsAre(0.25f, 0.0f, 0.75f));
  EXPECT_THAT(audio_bus->Channel(1)->Span(), ElementsAre(0.0f, -0.5f, 0.0f));
}

TEST(WebAudioBusTest, ReleaseOnEmptyBusReturnsNull) {
  WebAudioBus bus;
  EXPECT_EQ(bus.Release(), nullptr);

  ASSERT_TRUE(bus.TryInitialize(/*number_of_channels=*/1, /*length=*/4,
                                /*sample_rate=*/44100.0));
  EXPECT_NE(bus.Release(), nullptr);
  EXPECT_EQ(bus.Release(), nullptr);
}

TEST(WebAudioBusDeathTest, ChannelDataOutOfBoundsCrashes) {
  WebAudioBus bus;
  ASSERT_TRUE(bus.TryInitialize(/*number_of_channels=*/2, /*length=*/4,
                                /*sample_rate=*/48000.0));
  EXPECT_CHECK_DEATH(bus.ChannelData(2));
}

}  // namespace blink
