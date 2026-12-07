// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromecast/media/base/cast_decoder_buffer_impl.h"

#include <array>
#include <cstdint>

#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace chromecast {
namespace media {
namespace {

TEST(CastDecoderBufferImplTest, SpanRoundTrip) {
  constexpr auto kPayload = std::to_array<uint8_t>({1, 2, 3, 4, 5});
  auto buffer = base::MakeRefCounted<CastDecoderBufferImpl>(kPayload.size());

  EXPECT_EQ(buffer->stream_id(), kPrimary);
  EXPECT_FALSE(buffer->end_of_stream());
  EXPECT_FALSE(buffer->is_key_frame());
  EXPECT_EQ(buffer->decrypt_config(), nullptr);
  EXPECT_EQ(buffer->data_size(), kPayload.size());
  EXPECT_EQ(buffer->data_span().size(), kPayload.size());
  EXPECT_EQ(buffer->writable_span().size(), kPayload.size());

  buffer->writable_span().copy_from(kPayload);
  EXPECT_EQ(buffer->data_span(), base::span(kPayload));
  EXPECT_EQ(buffer->data(), buffer->data_span().data());
  EXPECT_EQ(buffer->writable_data(), buffer->writable_span().data());

  buffer->set_timestamp(base::Microseconds(42));
  EXPECT_EQ(buffer->timestamp(), 42);
}

TEST(CastDecoderBufferImplTest, SecondaryStreamId) {
  auto buffer = base::MakeRefCounted<CastDecoderBufferImpl>(4, kSecondary);
  EXPECT_EQ(buffer->stream_id(), kSecondary);
  EXPECT_FALSE(buffer->end_of_stream());
  EXPECT_EQ(buffer->data_size(), 4u);
}

TEST(CastDecoderBufferImplTest, ZeroSizedBufferIsNotEndOfStream) {
  auto buffer = base::MakeRefCounted<CastDecoderBufferImpl>(0);
  EXPECT_FALSE(buffer->end_of_stream());
  EXPECT_EQ(buffer->data_size(), 0u);
  EXPECT_TRUE(buffer->data_span().empty());
  EXPECT_TRUE(buffer->writable_span().empty());
}

TEST(CastDecoderBufferImplTest, CreateEOSBuffer) {
  auto primary_eos = CastDecoderBufferImpl::CreateEOSBuffer();
  EXPECT_EQ(primary_eos->stream_id(), kPrimary);
  EXPECT_TRUE(primary_eos->end_of_stream());
  EXPECT_EQ(primary_eos->decrypt_config(), nullptr);

  auto secondary_eos = CastDecoderBufferImpl::CreateEOSBuffer(kSecondary);
  EXPECT_EQ(secondary_eos->stream_id(), kSecondary);
  EXPECT_TRUE(secondary_eos->end_of_stream());
  EXPECT_EQ(secondary_eos->decrypt_config(), nullptr);
}

}  // namespace
}  // namespace media
}  // namespace chromecast
