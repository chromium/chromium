// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cast_streaming/browser/frame/mirroring_decoder_buffer_factory.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "media/base/decoder_buffer.h"
#include "third_party/openscreen/src/cast/streaming/public/encoded_frame.h"

namespace cast_streaming {

MirroringDecoderBufferFactory::ReferenceTimeOrigin::ReferenceTimeOrigin() =
    default;

MirroringDecoderBufferFactory::ReferenceTimeOrigin::~ReferenceTimeOrigin() =
    default;

openscreen::Clock::time_point
MirroringDecoderBufferFactory::ReferenceTimeOrigin::GetOrSet(
    openscreen::Clock::time_point reference_time) {
  if (!origin_) {
    origin_ = reference_time;
  }
  return *origin_;
}

MirroringDecoderBufferFactory::MirroringDecoderBufferFactory(
    int receiver_rtp_timebase,
    base::TimeDelta frame_duration,
    scoped_refptr<ReferenceTimeOrigin> reference_time_origin)
    : receiver_rtp_timebase_(receiver_rtp_timebase),
      frame_duration_(frame_duration),
      reference_time_origin_(std::move(reference_time_origin)) {
  CHECK(reference_time_origin_);
}

MirroringDecoderBufferFactory::~MirroringDecoderBufferFactory() = default;

scoped_refptr<media::DecoderBuffer>
MirroringDecoderBufferFactory::ToDecoderBuffer(
    const openscreen::cast::EncodedFrame& encoded_frame,
    base::span<const uint8_t> frame_data) {
  scoped_refptr<media::DecoderBuffer> decoder_buffer =
      media::DecoderBuffer::FromExternalMemory(
          std::make_unique<media::DecoderBuffer::UnownedExternalMemory>(
              frame_data));

  decoder_buffer->set_duration(frame_duration_);
  decoder_buffer->set_is_key_frame(
      encoded_frame.dependency ==
      openscreen::cast::EncodedFrame::Dependency::kKeyFrame);

  // Anchor each stream's first frame to the shared session `reference_time`
  // origin so audio and video share a common timeline even when a sender's
  // raw RTP origins differ (e.g. after remoting-to-mirroring renegotiation).
  // Clamp to non-negative timestamps so downstream decoders and renderers
  // (e.g. MediaCodecAudioDecoder and Starboard) never observe negative PTS or
  // StartPlayingFrom values. Advance subsequent frames by their RTP delta to
  // avoid jitter from RTCP clock-drift updates.
  if (!first_frame_rtp_timestamp_) {
    first_frame_rtp_timestamp_ = encoded_frame.rtp_timestamp;
    const openscreen::Clock::time_point origin =
        reference_time_origin_->GetOrSet(encoded_frame.reference_time);
    initial_playout_time_ =
        std::max(base::TimeDelta(),
                 base::Microseconds(
                     std::chrono::duration_cast<std::chrono::microseconds>(
                         encoded_frame.reference_time - origin)
                         .count()));
  }

  const base::TimeDelta rtp_delta = base::Microseconds(
      (encoded_frame.rtp_timestamp - *first_frame_rtp_timestamp_)
          .ToDuration<std::chrono::microseconds>(receiver_rtp_timebase_)
          .count());
  decoder_buffer->set_timestamp(
      std::max(base::TimeDelta(), initial_playout_time_ + rtp_delta));

  return decoder_buffer;
}

}  // namespace cast_streaming
