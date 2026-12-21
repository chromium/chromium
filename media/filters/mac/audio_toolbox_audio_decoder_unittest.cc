// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/mac/audio_toolbox_audio_decoder.h"

#include <stdint.h>

#include <array>
#include <memory>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "media/base/audio_buffer.h"
#include "media/base/audio_codecs.h"
#include "media/base/audio_decoder_config.h"
#include "media/base/channel_layout.h"
#include "media/base/decoder_buffer.h"
#include "media/base/decoder_status.h"
#include "media/base/encryption_scheme.h"
#include "media/base/media_switches.h"
#include "media/base/media_util.h"
#include "media/base/sample_format.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {

namespace {

// AudioSpecificConfig from media/test/data/noise-xhe-aac.mp4 (48 kHz, stereo,
// csfli=3, AudioPreRoll + CPE + FILL).
constexpr auto kNoise48kHzAsc = std::to_array<uint8_t>({
    0xf9, 0x46, 0x43, 0x62, 0x2c, 0xc0, 0x41, 0xf9, 0x3c,
    0xc0, 0x08, 0x5a, 0x00, 0x11, 0x38, 0x40, 0x02, 0x00,
    0x00, 0x27, 0xe4, 0x11, 0x9b, 0x2c, 0x00,
});

// Same as kNoise48kHzAsc, with element 0 (AudioPreRoll) and element 1 (CPE)
// swapped so ID_EXT_ELE_AUDIOPREROLL appears at element index 1.
constexpr auto kNoise48kHzPreRollAtIndex1Asc = std::to_array<uint8_t>({
    0xf9, 0x46, 0x43, 0x62, 0x24, 0x1f, 0x93, 0xcc, 0xc0,
    0xc0, 0x08, 0x5a, 0x00, 0x11, 0x38, 0x40, 0x02, 0x00,
    0x00, 0x27, 0xe4, 0x11, 0x9b, 0x2c, 0x00,
});

class AudioToolboxAudioDecoderTest : public testing::Test {
 protected:
  AudioToolboxAudioDecoderTest()
      : decoder_(std::make_unique<AudioToolboxAudioDecoder>(
            std::make_unique<NullMediaLog>())) {}

  AudioDecoderConfig MakeXheAacConfig(
      base::span<const uint8_t> extra_data) const {
    AudioDecoderConfig config(
        AudioCodec::kAAC, kSampleFormatF32, ChannelLayoutConfig::Stereo(),
        48000, std::vector<uint8_t>(extra_data.begin(), extra_data.end()),
        EncryptionScheme::kUnencrypted);
    config.set_profile(AudioCodecProfile::kXHE_AAC);
    return config;
  }

  DecoderStatus InitializeDecoder(const AudioDecoderConfig& config) {
    base::test::TestFuture<DecoderStatus> future;
    decoder_->Initialize(config, /*cdm_context=*/nullptr, future.GetCallback(),
                         base::DoNothing(), base::DoNothing());
    return future.Take();
  }

  DecoderStatus DecodePacket(base::span<const uint8_t> data,
                             base::TimeDelta timestamp = base::TimeDelta()) {
    auto buffer = DecoderBuffer::CopyFrom(data);
    buffer->set_timestamp(timestamp);
    base::test::TestFuture<DecoderStatus> future;
    decoder_->Decode(std::move(buffer), future.GetCallback());
    return future.Take();
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  std::unique_ptr<AudioToolboxAudioDecoder> decoder_;
};

TEST_F(AudioToolboxAudioDecoderTest, RejectsInvalidUsacExtraData) {
  EXPECT_EQ(InitializeDecoder(MakeXheAacConfig({})),
            DecoderStatus::Codes::kFailedToCreateDecoder);

  // AAC-LC (AOT 2) AudioSpecificConfig is not valid USAC.
  constexpr auto kAacLcAsc = std::to_array<uint8_t>({0x12, 0x10});
  EXPECT_EQ(InitializeDecoder(MakeXheAacConfig(kAacLcAsc)),
            DecoderStatus::Codes::kFailedToCreateDecoder);
}

TEST_F(AudioToolboxAudioDecoderTest, RejectsMalformedAudioPreRoll) {
  ASSERT_TRUE(InitializeDecoder(MakeXheAacConfig(kNoise48kHzAsc)).is_ok());

  // independency=1, extPayloadPresent=1, useDefaultLength=1 (invalid).
  constexpr auto kBadPreRollAu = std::to_array<uint8_t>({0xe0, 0x00});
  EXPECT_EQ(DecodePacket(kBadPreRollAu),
            DecoderStatus::Codes::kPlatformDecodeFailure);
}

TEST_F(AudioToolboxAudioDecoderTest, RejectsInBandChannelCountChange) {
  ASSERT_TRUE(InitializeDecoder(MakeXheAacConfig(kNoise48kHzAsc)).is_ok());

  // USAC access unit with an in-band AudioPreRoll switching to 48 kHz mono.
  constexpr auto kInBandMono48kHzSwitchAu =
      std::to_array<uint8_t>({0xc0, 0xca, 0x32, 0x11, 0xcc, 0x00, 0x00, 0x00});
  EXPECT_EQ(DecodePacket(kInBandMono48kHzSwitchAu),
            DecoderStatus::Codes::kPlatformDecodeFailure);
}

TEST_F(AudioToolboxAudioDecoderTest, RejectsInBandSampleRateChange) {
  ASSERT_TRUE(InitializeDecoder(MakeXheAacConfig(kNoise48kHzAsc)).is_ok());

  // USAC access unit with an in-band AudioPreRoll switching to 44.1 kHz stereo
  // (UsacConfig from media/test/data/noise-xhe-aac-44kHz.mp4 sample 12).
  constexpr auto kInBandRate44kHzSwitchAu = std::to_array<uint8_t>({
      0xc3, 0xbf, 0x84, 0x62, 0x2c, 0xc0, 0x51, 0x54, 0x28, 0x66, 0xc0,
      0x0a, 0xe4, 0x00, 0x04, 0x5a, 0x00, 0x11, 0x38, 0x40, 0x02, 0x00,
      0x00, 0x28, 0x12, 0x11, 0x9b, 0x2c, 0x00, 0x00, 0x00,
  });
  EXPECT_EQ(DecodePacket(kInBandRate44kHzSwitchAu),
            DecoderStatus::Codes::kPlatformDecodeFailure);
}

TEST_F(AudioToolboxAudioDecoderTest, RejectsInBandAudioPreRollRemoval) {
  ASSERT_TRUE(InitializeDecoder(MakeXheAacConfig(kNoise48kHzAsc)).is_ok());

  // USAC access unit with an in-band AudioPreRoll whose embedded 48 kHz stereo
  // UsacConfig omits ID_EXT_ELE_AUDIOPREROLL.
  constexpr auto kInBandNoPreRoll48kHzStereoSwitchAu =
      std::to_array<uint8_t>({0xc0, 0x86, 0x32, 0x20, 0x40, 0x00});
  EXPECT_EQ(DecodePacket(kInBandNoPreRoll48kHzStereoSwitchAu),
            DecoderStatus::Codes::kPlatformDecodeFailure);
}

TEST_F(AudioToolboxAudioDecoderTest, RejectsAudioPreRollOutsideElement0) {
  EXPECT_EQ(InitializeDecoder(MakeXheAacConfig(kNoise48kHzPreRollAtIndex1Asc)),
            DecoderStatus::Codes::kFailedToCreateDecoder);
}

TEST_F(AudioToolboxAudioDecoderTest, KillSwitchDisablesUsacValidation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kExtendedAudioBitstreamValidation);

  // Misplaced-AudioPreRoll ASC is accepted by AudioToolbox when Chrome's USAC
  // bitstream validation is disabled.
  EXPECT_TRUE(InitializeDecoder(MakeXheAacConfig(kNoise48kHzPreRollAtIndex1Asc))
                  .is_ok());
}

TEST_F(AudioToolboxAudioDecoderTest, RejectsInvalidUniDrcExtraData) {
  // Non-SBR 48 kHz stereo USAC ASC carrying a 6-band ID_EXT_ELE_UNI_DRC block.
  constexpr auto kInvalidUniDrcAsc = std::to_array<uint8_t>({
      0xf9, 0x46, 0x43, 0x22, 0x2c, 0xc0, 0xd3, 0x80, 0x01, 0x00, 0x10, 0x40,
      0x80, 0xd0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00,
  });
  EXPECT_EQ(InitializeDecoder(MakeXheAacConfig(kInvalidUniDrcAsc)),
            DecoderStatus::Codes::kFailedToCreateDecoder);
}

}  // namespace

}  // namespace media
