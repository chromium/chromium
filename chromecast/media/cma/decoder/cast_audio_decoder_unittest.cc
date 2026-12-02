// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromecast/media/api/cast_audio_decoder.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/task_environment.h"
#include "chromecast/media/api/decoder_buffer_base.h"
#include "chromecast/media/cma/base/decoder_buffer_adapter.h"
#include "chromecast/public/media/decoder_config.h"
#include "media/base/decoder_buffer.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace chromecast {
namespace media {
namespace {

// OpusHead identification header: version 1, stereo, no pre-skip, 48 kHz,
// no output gain, channel mapping family 0.
constexpr auto kOpusHead = std::to_array<uint8_t>({
    'O',  'p',  'u',  's',  'H',  'e',  'a',  'd',  0x01, 0x02,
    0x00, 0x00, 0x80, 0xbb, 0x00, 0x00, 0x00, 0x00, 0x00,
});

// A single 20 ms CELT-only Opus packet that decodes to silence.
constexpr auto kOpusSilencePacket = std::to_array<uint8_t>({0xf8, 0xff, 0xfe});

AudioConfig MakeOpusConfig() {
  AudioConfig config;
  config.codec = kCodecOpus;
  config.channel_layout = ChannelLayout::STEREO;
  config.sample_format = kSampleFormatF32;
  config.bytes_per_channel = 4;
  config.channel_number = 2;
  config.samples_per_second = 48000;
  config.extra_data.assign(kOpusHead.begin(), kOpusHead.end());
  return config;
}

struct DecodeResult {
  CastAudioDecoder::Status status;
  scoped_refptr<DecoderBufferBase> decoded;
};

class CastAudioDecoderTest : public testing::Test {
 protected:
  DecodeResult Decode(CastAudioDecoder& decoder,
                      base::span<const uint8_t> data) {
    auto buffer = ::media::DecoderBuffer::CopyFrom(data);
    buffer->set_timestamp(base::TimeDelta());

    std::optional<DecodeResult> result;
    base::RunLoop run_loop;
    decoder.Decode(
        base::MakeRefCounted<DecoderBufferAdapter>(std::move(buffer)),
        base::BindOnce(
            [](std::optional<DecodeResult>* result, base::OnceClosure done,
               CastAudioDecoder::Status status, const AudioConfig& config,
               scoped_refptr<DecoderBufferBase> decoded) {
              *result = DecodeResult{status, std::move(decoded)};
              std::move(done).Run();
            },
            &result, run_loop.QuitClosure()));
    run_loop.Run();
    return *result;
  }

  base::test::TaskEnvironment task_environment_;
};

TEST_F(CastAudioDecoderTest, DecodesOpus) {
  std::unique_ptr<CastAudioDecoder> decoder = CastAudioDecoder::Create(
      base::SingleThreadTaskRunner::GetCurrentDefault(), MakeOpusConfig(),
      CastAudioDecoder::kOutputPlanarFloat);
  ASSERT_TRUE(decoder);

  const DecodeResult result = Decode(*decoder, kOpusSilencePacket);
  EXPECT_EQ(CastAudioDecoder::kDecodeOk, result.status);
  ASSERT_TRUE(result.decoded);
  EXPECT_GT(result.decoded->data_size(), 0u);
}

}  // namespace
}  // namespace media
}  // namespace chromecast
