// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromecast/media/cma/pipeline/decrypt_util.h"

#include <array>
#include <cstdint>
#include <memory>
#include <utility>

#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "chromecast/media/base/cast_decoder_buffer_impl.h"
#include "chromecast/media/cma/base/decoder_buffer_adapter.h"
#include "media/base/decoder_buffer.h"
#include "media/base/decrypt_config.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace chromecast {
namespace media {
namespace {

TEST(DecoderBufferClearTest, ForwardsSpansAndClearsDecryptConfig) {
  constexpr auto kInitialData = std::to_array<uint8_t>({10, 20, 30, 40});
  constexpr auto kUpdatedData = std::to_array<uint8_t>({50, 60, 70, 80});

  auto media_buffer = ::media::DecoderBuffer::CopyFrom(kInitialData);
  media_buffer->set_timestamp(base::Microseconds(100));
  media_buffer->set_is_key_frame(true);
  media_buffer->set_decrypt_config(::media::DecryptConfig::CreateCencConfig(
      "key_id", "0123456789ABCDEF", /*subsamples=*/{}));

  auto adapter =
      base::MakeRefCounted<DecoderBufferAdapter>(kSecondary, media_buffer);
  ASSERT_NE(adapter->decrypt_config(), nullptr);

  auto clear_buffer = base::MakeRefCounted<DecoderBufferClear>(adapter);
  EXPECT_EQ(clear_buffer->decrypt_config(), nullptr);
  EXPECT_EQ(clear_buffer->stream_id(), kSecondary);
  EXPECT_EQ(clear_buffer->timestamp(), 100);
  EXPECT_TRUE(clear_buffer->is_key_frame());
  EXPECT_FALSE(clear_buffer->end_of_stream());
  EXPECT_EQ(clear_buffer->data_span(), base::span(kInitialData));
  EXPECT_EQ(clear_buffer->data(), adapter->data());
  EXPECT_EQ(clear_buffer->data_size(), kInitialData.size());

  clear_buffer->writable_span().copy_from(kUpdatedData);
  EXPECT_EQ(clear_buffer->data_span(), base::span(kUpdatedData));
  EXPECT_EQ(adapter->data_span(), base::span(kUpdatedData));
  EXPECT_EQ(clear_buffer->writable_data(), adapter->writable_data());

  clear_buffer->set_timestamp(base::Microseconds(250));
  EXPECT_EQ(clear_buffer->timestamp(), 250);
  EXPECT_EQ(adapter->timestamp(), 250);
}

TEST(DecoderBufferClearTest, ForwardsEndOfStream) {
  auto eos = CastDecoderBufferImpl::CreateEOSBuffer();
  auto clear_eos = base::MakeRefCounted<DecoderBufferClear>(eos);
  EXPECT_TRUE(clear_eos->end_of_stream());
  EXPECT_EQ(clear_eos->decrypt_config(), nullptr);
}

}  // namespace
}  // namespace media
}  // namespace chromecast
