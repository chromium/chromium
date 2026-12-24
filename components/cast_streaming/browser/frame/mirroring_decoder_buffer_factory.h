// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CAST_STREAMING_BROWSER_FRAME_MIRRORING_DECODER_BUFFER_FACTORY_H_
#define COMPONENTS_CAST_STREAMING_BROWSER_FRAME_MIRRORING_DECODER_BUFFER_FACTORY_H_

#include <optional>

#include "base/containers/span.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "components/cast_streaming/browser/common/decoder_buffer_factory.h"
#include "third_party/openscreen/src/cast/streaming/rtp_time.h"
#include "third_party/openscreen/src/platform/api/time.h"

namespace cast_streaming {

class MirroringDecoderBufferFactory : public DecoderBufferFactory {
 public:
  // Shared origin for anchoring audio and video mirroring streams onto a
  // common timeline using Open Screen's RTCP-synchronized `reference_time`.
  class ReferenceTimeOrigin : public base::RefCounted<ReferenceTimeOrigin> {
   public:
    ReferenceTimeOrigin();

    // Returns the session's shared origin, initializing it to `reference_time`
    // on the first call.
    openscreen::Clock::time_point GetOrSet(
        openscreen::Clock::time_point reference_time);

   private:
    friend class base::RefCounted<ReferenceTimeOrigin>;
    ~ReferenceTimeOrigin();

    std::optional<openscreen::Clock::time_point> origin_;
  };

  MirroringDecoderBufferFactory(
      int receiver_rtp_timebase,
      base::TimeDelta frame_duration,
      scoped_refptr<ReferenceTimeOrigin> reference_time_origin);
  ~MirroringDecoderBufferFactory() override;

  // DecoderBufferFactory implementation. The returned DecoderBuffer does not
  // own the media data, and its lifetime is tied to the `frame_data` span.
  scoped_refptr<media::DecoderBuffer> ToDecoderBuffer(
      const openscreen::cast::EncodedFrame& encoded_frame,
      base::span<const uint8_t> frame_data) override;

 private:
  const int receiver_rtp_timebase_;
  const base::TimeDelta frame_duration_;
  scoped_refptr<ReferenceTimeOrigin> reference_time_origin_;

  // RTP timestamp and anchored playout time of the first frame on this stream.
  // Subsequent frames advance monotonically from `initial_playout_time_` by
  // their RTP delta.
  std::optional<openscreen::cast::RtpTimeTicks> first_frame_rtp_timestamp_;
  base::TimeDelta initial_playout_time_;
};

}  // namespace cast_streaming

#endif  // COMPONENTS_CAST_STREAMING_BROWSER_FRAME_MIRRORING_DECODER_BUFFER_FACTORY_H_
