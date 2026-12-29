// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/android/media_codec_audio_decoder.h"

#include <stdint.h>

#include <array>
#include <memory>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "media/base/android/media_codec_bridge.h"
#include "media/base/android/mock_media_codec_bridge.h"
#include "media/base/android/mock_media_crypto_context.h"
#include "media/base/android/test_destruction_observable.h"
#include "media/base/audio_codecs.h"
#include "media/base/audio_decoder_config.h"
#include "media/base/channel_layout.h"
#include "media/base/decoder_buffer.h"
#include "media/base/decoder_status.h"
#include "media/base/decrypt_config.h"
#include "media/base/encryption_scheme.h"
#include "media/base/media_switches.h"
#include "media/base/sample_format.h"
#include "media/base/status.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"

using ::testing::_;
using ::testing::DoAll;
using ::testing::Return;
using ::testing::SetArgPointee;

namespace media {
namespace {

constexpr int kSampleRate = 48000;
constexpr int kInputBufferIndex = 42;

// Valid 48kHz stereo xHE-AAC AudioSpecificConfig (matching AACTest.XHE_AAC).
constexpr auto kXheAacExtraData = std::to_array<uint8_t>(
    {0xf9, 0x46, 0x43, 0x22, 0x2c, 0xc0, 0x4c, 0x00, 0x85, 0xa0, 0x01, 0x13,
     0x84, 0x00, 0x20, 0x00, 0x02, 0x50, 0x01, 0x19, 0x72, 0xc0, 0x00});

// AAC-LC (AOT 2) AudioSpecificConfig (not valid USAC).
constexpr auto kAacLcAsc = std::to_array<uint8_t>({0x12, 0x10});

// 48kHz stereo USAC ASC with ID_EXT_ELE_AUDIOPREROLL placed at element index 1.
constexpr auto kPreRollAtIndex1Asc = std::to_array<uint8_t>({
    0xf9, 0x46, 0x43, 0x62, 0x24, 0x1f, 0x93, 0xcc, 0xc0,
    0xc0, 0x08, 0x5a, 0x00, 0x11, 0x38, 0x40, 0x02, 0x00,
    0x00, 0x27, 0xe4, 0x11, 0x9b, 0x2c, 0x00,
});

// Non-SBR 48kHz stereo USAC ASC carrying a 6-band ID_EXT_ELE_UNI_DRC block.
constexpr auto kInvalidUniDrcAsc = std::to_array<uint8_t>({
    0xf9, 0x46, 0x43, 0x22, 0x2c, 0xc0, 0xd3, 0x80, 0x01, 0x00, 0x10, 0x40,
    0x80, 0xd0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00,
});

// Malformed AudioPreRoll access unit: independency=1, extPayloadPresent=1,
// useDefaultLength=1 (invalid).
constexpr auto kBadPreRollAu = std::to_array<uint8_t>({0xe0, 0x00});

// USAC access unit with an in-band AudioPreRoll switching to a different valid
// 48kHz stereo UsacConfig (from media/test/data/noise-xhe-aac.mp4).
constexpr auto kInBandValid48kHzSwitchAu = std::to_array<uint8_t>({
    0xc3, 0x1e, 0xe3, 0x62, 0x2c, 0xc0, 0x41, 0xf9, 0x3c,
    0xc0, 0x08, 0x5a, 0x00, 0x11, 0x38, 0x40, 0x02, 0x00,
    0x00, 0x27, 0xe4, 0x11, 0x9b, 0x2c, 0x00, 0x00,
});

// USAC access unit with an in-band AudioPreRoll switching to 48kHz mono.
constexpr auto kInBandMono48kHzSwitchAu =
    std::to_array<uint8_t>({0xc0, 0xca, 0x32, 0x11, 0xcc, 0x00, 0x00, 0x00});

// USAC access unit with an in-band AudioPreRoll switching to 44.1kHz stereo.
constexpr auto kInBandRate44kHzSwitchAu = std::to_array<uint8_t>({
    0xc3, 0xbf, 0x84, 0x62, 0x2c, 0xc0, 0x51, 0x54, 0x28, 0x66, 0xc0,
    0x0a, 0xe4, 0x00, 0x04, 0x5a, 0x00, 0x11, 0x38, 0x40, 0x02, 0x00,
    0x00, 0x28, 0x12, 0x11, 0x9b, 0x2c, 0x00, 0x00, 0x00,
});

// USAC access unit with an in-band AudioPreRoll carrying kInvalidUniDrcAsc's
// invalid 6-band non-SBR uniDrcConfig.
constexpr auto kInBandInvalidUniDrcSwitchAu = std::to_array<uint8_t>({
    0xc2, 0xfe, 0xc3, 0x22, 0x2c, 0xc0, 0xd3, 0x80, 0x01,
    0x00, 0x10, 0x40, 0x80, 0xd0, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00,
});

AudioDecoderConfig CreateXheAacConfig(
    base::span<const uint8_t> extra_data = kXheAacExtraData,
    EncryptionScheme encryption_scheme = EncryptionScheme::kUnencrypted) {
  AudioDecoderConfig config(
      AudioCodec::kAAC, kSampleFormatS16, ChannelLayoutConfig::Stereo(),
      kSampleRate, std::vector<uint8_t>(extra_data.begin(), extra_data.end()),
      encryption_scheme);
  config.set_profile(AudioCodecProfile::kXHE_AAC);
  return config;
}

scoped_refptr<DecoderBuffer> CreateTestBuffer(int timestamp_ms,
                                              base::span<const uint8_t> data) {
  auto buffer = DecoderBuffer::CopyFrom(data);
  buffer->set_timestamp(base::Milliseconds(timestamp_ms));
  buffer->set_duration(base::Milliseconds(20));
  return buffer;
}

scoped_refptr<DecoderBuffer> CreateTestBuffer(int timestamp_ms) {
  // Leading 0x00 has usacIndependencyFlag=0 and usacExtElementPresent=0 so it
  // represents a regular USAC access unit without an AudioPreRoll payload.
  static constexpr uint8_t kPayload[] = {0x00, 0xAD, 0xBE, 0xEF};
  return CreateTestBuffer(timestamp_ms, kPayload);
}

class MediaCodecAudioDecoderUsacTest : public testing::Test {
 protected:
  MediaCodecAudioDecoderUsacTest()
      : decoder_(std::make_unique<MediaCodecAudioDecoder>(
            task_environment_.GetMainThreadTaskRunner())) {}

  testing::NiceMock<MockMediaCodecBridge>* InstallMockBridge(
      const AudioDecoderConfig& config = CreateXheAacConfig()) {
    auto bridge = std::make_unique<testing::NiceMock<MockMediaCodecBridge>>();
    auto* bridge_ptr = bridge.get();
    EXPECT_TRUE(decoder_->InitializeForTesting(
        config, base::DoNothing(), base::DoNothing(), std::move(bridge)));
    return bridge_ptr;
  }

  void ExpectQueuedClearInput(MockMediaCodecBridge* bridge) {
    EXPECT_CALL(*bridge, DequeueInputBuffer(_, _))
        .WillOnce(
            DoAll(SetArgPointee<1>(kInputBufferIndex), Return(OkStatus())));
    EXPECT_CALL(*bridge, QueueInputBuffer(kInputBufferIndex, _, _))
        .WillOnce(Return(OkStatus()));
  }

  DecoderStatus InitializeDecoder(const AudioDecoderConfig& config) {
    base::test::TestFuture<DecoderStatus> init_future;
    decoder_->Initialize(config, /*cdm_context=*/nullptr,
                         init_future.GetCallback(), base::DoNothing(),
                         base::DoNothing());
    return init_future.Take();
  }

  DecoderStatus DecodeBuffer(scoped_refptr<DecoderBuffer> buffer) {
    base::test::TestFuture<DecoderStatus> decode_future;
    decoder_->Decode(std::move(buffer), decode_future.GetCallback());
    return decode_future.Take();
  }

  void ResetDecoder() {
    base::test::TestFuture<void> reset_future;
    decoder_->Reset(reset_future.GetCallback());
    EXPECT_TRUE(reset_future.Wait());
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  std::unique_ptr<MediaCodecAudioDecoder> decoder_;
};

TEST_F(MediaCodecAudioDecoderUsacTest, RejectsInvalidUsacExtraData) {
  const std::array<base::span<const uint8_t>, 4> invalid_configs = {
      base::span<const uint8_t>(),
      kAacLcAsc,
      kPreRollAtIndex1Asc,
      kInvalidUniDrcAsc,
  };

  for (const auto& extra_data : invalid_configs) {
    auto bridge = std::make_unique<testing::NiceMock<MockMediaCodecBridge>>();
    auto destruction_observer = bridge->CreateDestructionObserver();
    destruction_observer->ExpectDestruction();

    EXPECT_FALSE(decoder_->InitializeForTesting(
        CreateXheAacConfig(extra_data), base::DoNothing(), base::DoNothing(),
        std::move(bridge)));
    EXPECT_TRUE(destruction_observer->destructed());

    EXPECT_EQ(InitializeDecoder(CreateXheAacConfig(extra_data)),
              DecoderStatus::Codes::kFailedToCreateDecoder);
  }
}

TEST_F(MediaCodecAudioDecoderUsacTest,
       RejectsUsacExtraDataWithoutXheAacProfile) {
  const std::array<base::span<const uint8_t>, 2> usac_configs = {
      kXheAacExtraData,
      kInvalidUniDrcAsc,
  };
  for (const auto& extra_data : usac_configs) {
    AudioDecoderConfig clear_config(
        AudioCodec::kAAC, kSampleFormatS16, ChannelLayoutConfig::Stereo(),
        kSampleRate, std::vector<uint8_t>(extra_data.begin(), extra_data.end()),
        EncryptionScheme::kUnencrypted);
    ASSERT_EQ(clear_config.profile(), AudioCodecProfile::kUnknown);

    auto bridge = std::make_unique<testing::NiceMock<MockMediaCodecBridge>>();
    auto destruction_observer = bridge->CreateDestructionObserver();
    destruction_observer->ExpectDestruction();
    EXPECT_FALSE(decoder_->InitializeForTesting(
        clear_config, base::DoNothing(), base::DoNothing(), std::move(bridge)));
    EXPECT_TRUE(destruction_observer->destructed());

    base::test::ScopedFeatureList allow_clear_fallback;
    allow_clear_fallback.InitAndDisableFeature(
        kStrictMediaCodecAudioDecoderSupport);
    EXPECT_EQ(InitializeDecoder(clear_config),
              DecoderStatus::Codes::kFailedToCreateDecoder);
  }

  // Non-USAC AAC extradata with kUnknown profile remains accepted.
  AudioDecoderConfig aac_lc_config(
      AudioCodec::kAAC, kSampleFormatS16, ChannelLayoutConfig::Stereo(),
      kSampleRate, std::vector<uint8_t>(kAacLcAsc.begin(), kAacLcAsc.end()),
      EncryptionScheme::kUnencrypted);
  EXPECT_NE(InstallMockBridge(aac_lc_config), nullptr);
}

TEST_F(MediaCodecAudioDecoderUsacTest, RejectsMalformedInBandAudioPreRoll) {
  auto* bridge = InstallMockBridge();

  EXPECT_CALL(*bridge, DequeueInputBuffer(_, _)).Times(0);
  EXPECT_CALL(*bridge, QueueInputBuffer(_, _, _)).Times(0);

  EXPECT_EQ(DecodeBuffer(CreateTestBuffer(0, kBadPreRollAu)),
            DecoderStatus::Codes::kPlatformDecodeFailure);

  // Subsequent Decode() must fail in STATE_ERROR without touching the bridge.
  EXPECT_EQ(DecodeBuffer(CreateTestBuffer(20)),
            DecoderStatus::Codes::kPlatformDecodeFailure);
  testing::Mock::VerifyAndClearExpectations(bridge);

  // Resetting out of STATE_ERROR preserves USAC validation.
  EXPECT_CALL(*bridge, Flush()).WillOnce(Return(OkStatus()));
  ResetDecoder();
  testing::Mock::VerifyAndClearExpectations(bridge);

  EXPECT_CALL(*bridge, DequeueInputBuffer(_, _)).Times(0);
  EXPECT_CALL(*bridge, QueueInputBuffer(_, _, _)).Times(0);
  EXPECT_EQ(DecodeBuffer(CreateTestBuffer(40, kBadPreRollAu)),
            DecoderStatus::Codes::kPlatformDecodeFailure);
}

TEST_F(MediaCodecAudioDecoderUsacTest, RejectsInvalidInBandConfigSwitches) {
  const std::array<base::span<const uint8_t>, 3> invalid_switches = {
      kInBandMono48kHzSwitchAu,
      kInBandRate44kHzSwitchAu,
      kInBandInvalidUniDrcSwitchAu,
  };

  for (const auto& access_unit : invalid_switches) {
    auto* bridge = InstallMockBridge();
    EXPECT_CALL(*bridge, DequeueInputBuffer(_, _)).Times(0);
    EXPECT_CALL(*bridge, QueueInputBuffer(_, _, _)).Times(0);

    EXPECT_EQ(DecodeBuffer(CreateTestBuffer(0, access_unit)),
              DecoderStatus::Codes::kPlatformDecodeFailure);
  }
}

TEST_F(MediaCodecAudioDecoderUsacTest, AcceptsValidInBandConfigSwitchAndReset) {
  auto* bridge = InstallMockBridge();

  // Valid 48kHz stereo in-band switch passes through to MediaCodec.
  ExpectQueuedClearInput(bridge);
  EXPECT_TRUE(
      DecodeBuffer(CreateTestBuffer(0, kInBandValid48kHzSwitchAu)).is_ok());
  testing::Mock::VerifyAndClearExpectations(bridge);

  // Repeating the same config hits the unchanged fast path.
  ExpectQueuedClearInput(bridge);
  EXPECT_TRUE(
      DecodeBuffer(CreateTestBuffer(20, kInBandValid48kHzSwitchAu)).is_ok());
  testing::Mock::VerifyAndClearExpectations(bridge);

  // Reset flushes in place and keeps USAC validation active.
  EXPECT_CALL(*bridge, Flush()).WillOnce(Return(OkStatus()));
  ResetDecoder();
  testing::Mock::VerifyAndClearExpectations(bridge);

  ExpectQueuedClearInput(bridge);
  EXPECT_TRUE(DecodeBuffer(CreateTestBuffer(40)).is_ok());
  testing::Mock::VerifyAndClearExpectations(bridge);

  // Subsequent invalid in-band switch is still rejected before queuing input.
  EXPECT_CALL(*bridge, DequeueInputBuffer(_, _)).Times(0);
  EXPECT_CALL(*bridge, QueueInputBuffer(_, _, _)).Times(0);
  EXPECT_EQ(DecodeBuffer(CreateTestBuffer(60, kInBandInvalidUniDrcSwitchAu)),
            DecoderStatus::Codes::kPlatformDecodeFailure);
}

TEST_F(MediaCodecAudioDecoderUsacTest, RejectsEncryptedXheAac) {
  // Encrypted xHE-AAC configs are rejected during Initialize().
  EXPECT_EQ(InitializeDecoder(
                CreateXheAacConfig(kXheAacExtraData, EncryptionScheme::kCenc)),
            DecoderStatus::Codes::kUnsupportedEncryptionMode);

  // Encrypted AAC configs carrying USAC (AOT 42) extradata are also rejected
  // even if the profile was not explicitly marked kXHE_AAC.
  AudioDecoderConfig unknown_profile_usac_config(
      AudioCodec::kAAC, kSampleFormatS16, ChannelLayoutConfig::Stereo(),
      kSampleRate,
      std::vector<uint8_t>(kXheAacExtraData.begin(), kXheAacExtraData.end()),
      EncryptionScheme::kCenc);
  EXPECT_EQ(InitializeDecoder(unknown_profile_usac_config),
            DecoderStatus::Codes::kUnsupportedEncryptionMode);

  // InitializeForTesting() rejects encrypted xHE-AAC and destroys the bridge.
  auto rejected_bridge =
      std::make_unique<testing::NiceMock<MockMediaCodecBridge>>();
  auto destruction_observer = rejected_bridge->CreateDestructionObserver();
  destruction_observer->ExpectDestruction();
  EXPECT_FALSE(decoder_->InitializeForTesting(
      CreateXheAacConfig(kXheAacExtraData, EncryptionScheme::kCenc),
      base::DoNothing(), base::DoNothing(), std::move(rejected_bridge)));
  EXPECT_TRUE(destruction_observer->destructed());

  // Encrypted access units on a clear-initialized xHE-AAC decoder are rejected
  // without touching the bridge.
  auto* bridge = InstallMockBridge();
  auto encrypted_buffer = CreateTestBuffer(0, kBadPreRollAu);
  encrypted_buffer->set_decrypt_config(DecryptConfig::CreateCencConfig(
      "0123456789abcdef", "0123456789abcdef", {}));

  EXPECT_CALL(*bridge, DequeueInputBuffer(_, _)).Times(0);
  EXPECT_CALL(*bridge, QueueInputBuffer(_, _, _)).Times(0);
  EXPECT_CALL(*bridge, QueueSecureInputBuffer(_, _, _, _)).Times(0);
  EXPECT_EQ(DecodeBuffer(std::move(encrypted_buffer)),
            DecoderStatus::Codes::kUnsupportedEncryptionMode);

  // Subsequent Decode() must fail in STATE_ERROR without touching the bridge.
  EXPECT_EQ(DecodeBuffer(CreateTestBuffer(20)),
            DecoderStatus::Codes::kPlatformDecodeFailure);
}

TEST_F(MediaCodecAudioDecoderUsacTest, KillSwitchDisablesUsacValidation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kExtendedAudioBitstreamValidation);

  auto* bridge = InstallMockBridge(CreateXheAacConfig(kInvalidUniDrcAsc));
  ExpectQueuedClearInput(bridge);
  EXPECT_TRUE(DecodeBuffer(CreateTestBuffer(0, kBadPreRollAu)).is_ok());
  testing::Mock::VerifyAndClearExpectations(bridge);

  // Disabling the kill switch also re-enables encrypted xHE-AAC decoding.
  auto* encrypted_bridge = InstallMockBridge(
      CreateXheAacConfig(kXheAacExtraData, EncryptionScheme::kCenc));
  auto encrypted_buffer = CreateTestBuffer(20, kBadPreRollAu);
  encrypted_buffer->set_decrypt_config(DecryptConfig::CreateCencConfig(
      "0123456789abcdef", "0123456789abcdef", {}));

  EXPECT_CALL(*encrypted_bridge, DequeueInputBuffer(_, _))
      .WillOnce(DoAll(SetArgPointee<1>(kInputBufferIndex), Return(OkStatus())));
  EXPECT_CALL(*encrypted_bridge,
              QueueSecureInputBuffer(kInputBufferIndex, _, _, _))
      .WillOnce(Return(OkStatus()));
  EXPECT_TRUE(DecodeBuffer(std::move(encrypted_buffer)).is_ok());
}

TEST_F(MediaCodecAudioDecoderUsacTest,
       RejectsOverlappingInitializeWhileWaitingForMediaCrypto) {
  MockMediaCryptoContext cdm_context(/*has_media_crypto_context=*/true);
  // Destroy `decoder_` before `cdm_context` goes out of scope since
  // ~MediaCodecAudioDecoder() unregisters from `media_crypto_context_`.
  base::ScopedClosureRunner reset_decoder(base::BindOnce(
      [](std::unique_ptr<MediaCodecAudioDecoder>* decoder) {
        decoder->reset();
      },
      &decoder_));

  AudioDecoderConfig encrypted_opus_config(
      AudioCodec::kOpus, kSampleFormatS16, ChannelLayoutConfig::Stereo(),
      kSampleRate, {}, EncryptionScheme::kCenc);
  base::test::TestFuture<DecoderStatus> init1_future;
  decoder_->Initialize(encrypted_opus_config, &cdm_context,
                       init1_future.GetCallback(), base::DoNothing(),
                       base::DoNothing());
  ASSERT_TRUE(cdm_context.media_crypto_ready_cb_);
  EXPECT_FALSE(decoder_->NeedsBitstreamConversion());

  // Overlapping Initialize() calls while waiting for MediaCrypto must fail
  // without overwriting `config_` or disturbing the pending callback.
  EXPECT_EQ(InitializeDecoder(CreateXheAacConfig(kInvalidUniDrcAsc)),
            DecoderStatus::Codes::kFailedToCreateDecoder);
  EXPECT_FALSE(decoder_->NeedsBitstreamConversion());
  EXPECT_EQ(InitializeDecoder(CreateXheAacConfig(kXheAacExtraData)),
            DecoderStatus::Codes::kFailedToCreateDecoder);
  EXPECT_FALSE(decoder_->NeedsBitstreamConversion());

  auto bridge = std::make_unique<testing::NiceMock<MockMediaCodecBridge>>();
  auto destruction_observer = bridge->CreateDestructionObserver();
  destruction_observer->ExpectDestruction();
  EXPECT_FALSE(
      decoder_->InitializeForTesting(CreateXheAacConfig(), base::DoNothing(),
                                     base::DoNothing(), std::move(bridge)));
  EXPECT_TRUE(destruction_observer->destructed());
  EXPECT_FALSE(decoder_->NeedsBitstreamConversion());

  // The pending MediaCrypto callback still completes the first Initialize().
  std::move(cdm_context.media_crypto_ready_cb_)
      .Run(jni_zero::ScopedJavaGlobalRef<JMediaCrypto>(), false);
  EXPECT_EQ(init1_future.Take(),
            DecoderStatus::Codes::kUnsupportedEncryptionMode);

  // Once MediaCrypto resolution completes, subsequent initialization works.
  InstallMockBridge(CreateXheAacConfig());
  EXPECT_TRUE(decoder_->NeedsBitstreamConversion());
}

}  // namespace
}  // namespace media
