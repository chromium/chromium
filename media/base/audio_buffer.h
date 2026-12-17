// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_BASE_AUDIO_BUFFER_H_
#define MEDIA_BASE_AUDIO_BUFFER_H_

#include <stddef.h>
#include <stdint.h>

#include <cstdint>
#include <list>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/memory/aligned_memory.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "base/memory/raw_span.h"
#include "base/memory/ref_counted.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/types/pass_key.h"
#include "media/base/channel_layout.h"
#include "media/base/media_export.h"
#include "media/base/sample_format.h"

namespace media {
class AudioBufferMemoryPool;
class AudioBus;

// An audio buffer that takes a copy of the data passed to it, holds it, and
// copies it into an AudioBus when needed. Also supports an end of stream
// marker.
class MEDIA_EXPORT AudioBuffer
    : public base::RefCountedThreadSafe<AudioBuffer> {
 public:
  REQUIRE_ADOPTION_FOR_REFCOUNTED_TYPE();

  struct MEDIA_EXPORT ExternalMemory {
   public:
    explicit ExternalMemory(base::span<uint8_t> span);
    virtual ~ExternalMemory();
    ExternalMemory(const ExternalMemory&) = delete;
    ExternalMemory& operator=(const ExternalMemory&) = delete;

    base::span<uint8_t> span() { return span_; }

   protected:
    ExternalMemory();
    ExternalMemory(ExternalMemory&&);
    ExternalMemory& operator=(ExternalMemory&&);

    // Subclasses that own the backing storage must clear `span_` before
    // destroying it.
    base::raw_span<uint8_t> span_;
  };


  // Create an AudioBuffer whose channel data is copied from `data`. For
  // interleaved data, `data` must contain exactly one span, which must contain
  // the data for all channels. For planar data, `data` must contain exactly
  // `channel_count` spans, each with exactly `frame_count` frames of data for
  // one channel. `frame_count` is the number of frames in each buffer. `data`
  // must not be empty and `frame_count` must be >= 0. For optimal efficiency
  // when many buffers are being created, a
  // AudioBufferMemoryPool can be provided to avoid thrashing memory.
  using AudioBufferData = base::span<const base::span<const uint8_t>>;
  static scoped_refptr<AudioBuffer> CopyFrom(
      SampleFormat sample_format,
      ChannelLayout channel_layout,
      int channel_count,
      int sample_rate,
      int frame_count,
      AudioBufferData data,
      const base::TimeDelta timestamp,
      scoped_refptr<AudioBufferMemoryPool> pool = nullptr);

  // Create an AudioBuffer from a copy of the data in `audio_bus` and a given
  // `channel_layout`. For optimal efficiency when many buffers are being
  // created, a AudioBufferMemoryPool can be provided to avoid thrashing memory.
  static scoped_refptr<AudioBuffer> CopyFrom(
      ChannelLayout channel_layout,
      int sample_rate,
      const base::TimeDelta timestamp,
      const AudioBus* audio_bus,
      scoped_refptr<AudioBufferMemoryPool> pool = nullptr);

  // Create an AudioBuffer from a copy of the data in `audio_bus`.
  // For optimal efficiency when many buffers are being created, a
  // AudioBufferMemoryPool can be provided to avoid thrashing memory.
  static scoped_refptr<AudioBuffer> CopyFrom(
      int sample_rate,
      const base::TimeDelta timestamp,
      const AudioBus* audio_bus,
      scoped_refptr<AudioBufferMemoryPool> pool = nullptr);


  // Create an AudioBuffer for compressed bitstream. Its channel data is copied
  // from `data`. For the span overload, the size is `data.size()`. For the
  // raw-pointer overload, the size is `data_size`. `data` must not be
  // null/empty and `frame_count` must be >= 0.
  static scoped_refptr<AudioBuffer> CopyBitstreamFrom(
      SampleFormat sample_format,
      ChannelLayout channel_layout,
      int channel_count,
      int sample_rate,
      int frame_count,
      const base::span<const uint8_t> data,
      const base::TimeDelta timestamp,
      scoped_refptr<AudioBufferMemoryPool> pool = nullptr);

  // Create an AudioBuffer with `frame_count` frames. Buffer is allocated, but
  // not initialized. Timestamp and duration are set to kNoTimestamp. For
  // optimal efficiency when many buffers are being created, a
  // AudioBufferMemoryPool can be provided to avoid thrashing memory.
  static scoped_refptr<AudioBuffer> CreateBuffer(
      SampleFormat sample_format,
      ChannelLayout channel_layout,
      int channel_count,
      int sample_rate,
      int frame_count,
      scoped_refptr<AudioBufferMemoryPool> pool = nullptr);

  // Create an AudioBuffer for compressed bitstream. Buffer is allocated, but
  // not initialized. Timestamp and duration are set to kNoTimestamp.
  static scoped_refptr<AudioBuffer> CreateBitstreamBuffer(
      SampleFormat sample_format,
      ChannelLayout channel_layout,
      int channel_count,
      int sample_rate,
      int frame_count,
      size_t data_size,
      scoped_refptr<AudioBufferMemoryPool> pool = nullptr);

  // Create an empty AudioBuffer with `frame_count` frames.
  static scoped_refptr<AudioBuffer> CreateEmptyBuffer(
      ChannelLayout channel_layout,
      int channel_count,
      int sample_rate,
      int frame_count,
      const base::TimeDelta timestamp);

  // Creates a AudioBuffer with ExternalMemory.
  // `external_memory` is owned by AudioBuffer until it is destroyed.
  // This method CHECK() fails
  //   1. `external_memory` isn't large enough to fit all the data described
  //      by `frame_count` and `channel_count`.
  //   2. `external_memory` is not aligned to `sample_format` requirements.
  static scoped_refptr<AudioBuffer> CreateFromExternalMemory(
      SampleFormat sample_format,
      ChannelLayout channel_layout,
      int channel_count,
      int sample_rate,
      int frame_count,
      const base::TimeDelta timestamp,
      std::unique_ptr<ExternalMemory> external_memory);

  // Helper function that creates a new AudioBus which wraps `audio_buffer` and
  // takes a reference on it, if the memory layout (e.g. `sample_format_`) is
  // compatible with wrapping. Otherwise, this copies `audio_buffer` to a new
  // AudioBus, using ReadFrames().
  static std::unique_ptr<AudioBus> WrapOrCopyToAudioBus(
      scoped_refptr<AudioBuffer> audio_buffer);

  // Create an AudioBuffer indicating we've reached end of stream.
  // Calling any method other than end_of_stream() on the resulting buffer
  // is disallowed.
  static scoped_refptr<AudioBuffer> CreateEOSBuffer();

  // Allocates aligned contiguous buffer to hold all channel data (1 block for
  // interleaved data, `channel_count` blocks for planar data), and copies
  // input data to the allocated buffer(s). If `data` is empty, no data is
  // copied. If `create_buffer` is false, no data buffer is created (or copied
  // to).
  AudioBuffer(base::PassKey<AudioBuffer>,
              SampleFormat sample_format,
              ChannelLayout channel_layout,
              int channel_count,
              int sample_rate,
              int frame_count,
              bool create_buffer,
              AudioBufferData data,
              const size_t data_size,
              const base::TimeDelta timestamp,
              scoped_refptr<AudioBufferMemoryPool> pool);
  // Takes ownership over a contiguous buffer to hold all channel data
  // (1 block for interleaved data, `channel_count` blocks for planar data).
  AudioBuffer(base::PassKey<AudioBuffer>,
              SampleFormat sample_format,
              ChannelLayout channel_layout,
              int channel_count,
              int sample_rate,
              int frame_count,
              const base::TimeDelta timestamp,
              std::unique_ptr<ExternalMemory> external_memory);
  AudioBuffer() = delete;
  AudioBuffer(const AudioBuffer&) = delete;
  AudioBuffer& operator=(const AudioBuffer&) = delete;

  // Update sample rate and computed duration.
  // TODO(chcunningham): Remove this upon patching FFmpeg's AAC decoder to
  // provide the correct sample rate at the boundary of an implicit config
  // change.
  void AdjustSampleRate(int sample_rate);

  // Copy frames into `dest`. `frames_to_copy` is the number of frames to copy.
  // `source_frame_offset` specifies how many frames in the buffer to skip
  // first. `dest_frame_offset` is the frame offset in `dest`. `dest`'s
  // `is_bitstream_format()` must match `IsBitstreamFormat()`. For PCM formats,
  // frames are converted and clipped into planar float32 data.
  void ReadFrames(int frames_to_copy,
                  int source_frame_offset,
                  int dest_frame_offset,
                  AudioBus* dest) const;

  // Trim an AudioBuffer by removing `frames_to_trim` frames from the start.
  // `duration()` is adjusted to reflect the fewer frames; `timestamp()` is not
  // modified.
  // Note: invalidates previously obtained data spans and may break channel
  //       alignment (causing `WrapOrCopyToAudioBus()` to fall back to copying
  //       for `kSampleFormatPlanarF32` buffers).
  void TrimStart(int frames_to_trim);

  // Trim an AudioBuffer by removing `frames_to_trim` frames from the end.
  // `duration()` is adjusted to reflect the fewer frames.
  // Note: invalidates previously obtained data spans.
  void TrimEnd(int frames_to_trim);

  // Trim an AudioBuffer by removing `end - start` frames from [`start`, `end`).
  // Even if `start` is zero, `timestamp()` is not adjusted, only `duration()`.
  // Note: invalidates previously obtained data spans, and when `start == 0`,
  //       may break channel alignment (see `TrimStart()`).
  void TrimRange(int start, int end);

  // Return true if the buffer contains compressed bitstream.
  bool IsBitstreamFormat() const;

  // Return the number of channels.
  int channel_count() const { return channel_count_; }

  // Return the number of frames held.
  int frame_count() const { return adjusted_frame_count_; }

  // Return the sample rate.
  int sample_rate() const { return sample_rate_; }

  // Return the sample format of the internal buffer, not that of what is
  // returned by ReadFrames().
  SampleFormat sample_format() const { return sample_format_; }

  // Return the channel layout.
  ChannelLayout channel_layout() const { return channel_layout_; }

  base::TimeDelta timestamp() const { return timestamp_; }
  base::TimeDelta duration() const { return duration_; }
  void set_timestamp(base::TimeDelta timestamp) { timestamp_ = timestamp; }

  // If there's no data in this buffer, it represents end of stream.
  bool end_of_stream() const { return end_of_stream_; }

  // Provides spanified access to compressed bitstream data.
  // Disallowed on planar, interleaved, empty, or end-of-stream buffers.
  base::span<uint8_t> bitstream_data() const LIFETIME_BOUND {
    CHECK(!end_of_stream_);
    CHECK(IsBitstreamFormat());
    CHECK(data_);
    CHECK_EQ(channel_spans_.size(), 1u);
    return channel_spans_[0];
  }

  // Provides spanified access to interleaved audio data.
  // Disallowed on planar, bitstream, empty, or end-of-stream buffers.
  base::span<uint8_t> interleaved_data() const LIFETIME_BOUND {
    CHECK(!end_of_stream_);
    CHECK(media::IsInterleaved(sample_format_));
    CHECK(data_);
    CHECK_EQ(channel_spans_.size(), 1u);
    return channel_spans_[0];
  }

  // Returns true if `SampleType` is the matching C++ type for `format`.
  template <typename SampleType>
  static constexpr bool IsCompatibleSampleFormat(SampleFormat format) {
    using RawType = std::remove_cv_t<SampleType>;
    if constexpr (std::is_same_v<RawType, float>) {
      return format == kSampleFormatF32 || format == kSampleFormatPlanarF32;
    } else if constexpr (std::is_same_v<RawType, int16_t>) {
      return format == kSampleFormatS16 || format == kSampleFormatPlanarS16;
    } else if constexpr (std::is_same_v<RawType, int32_t>) {
      return format == kSampleFormatS32 || format == kSampleFormatPlanarS32 ||
             format == kSampleFormatS24;
    } else if constexpr (std::is_same_v<RawType, uint8_t>) {
      return format == kSampleFormatU8 || format == kSampleFormatPlanarU8;
    } else {
      return false;
    }
  }

  // Provides strongly-typed spanified access to interleaved audio data.
  // Disallowed on planar, bitstream, empty, or end-of-stream buffers.
  template <typename SampleType>
  base::span<SampleType> interleaved_data_cast() const LIFETIME_BOUND {
    CHECK(IsCompatibleSampleFormat<SampleType>(sample_format_));
    return base::subtle::reinterpret_span<SampleType>(interleaved_data());
  }

  // Provides spanified access to planar audio channels. Each element in the
  // returned span corresponds to one channel.
  // Disallowed on interleaved, bitstream, empty, or end-of-stream buffers.
  base::span<const base::span<uint8_t>> planar_data() const LIFETIME_BOUND {
    CHECK(!end_of_stream_);
    CHECK(media::IsPlanar(sample_format_));
    CHECK(data_);
    CHECK_EQ(channel_spans_.size(), static_cast<size_t>(channel_count_));
    return channel_spans_;
  }

  // Convenience accessor for a single planar channel.
  // Disallowed on interleaved, bitstream, empty, or end-of-stream buffers.
  base::span<uint8_t> planar_channel(size_t channel) const LIFETIME_BOUND {
    return planar_data()[channel];
  }

  // Provides strongly-typed spanified access to a single planar audio channel.
  // Disallowed on interleaved, bitstream, empty, or end-of-stream buffers.
  template <typename SampleType>
  base::span<SampleType> planar_channel_cast(size_t channel) const
      LIFETIME_BOUND {
    CHECK(IsCompatibleSampleFormat<SampleType>(sample_format_));
    return base::subtle::reinterpret_span<SampleType>(planar_channel(channel));
  }

  // The size of allocated data memory block. For planar formats channels go
  // sequentially in this block.
  size_t data_size() const { return data_size_; }

 private:
  friend class base::RefCountedThreadSafe<AudioBuffer>;

  virtual ~AudioBuffer();

  enum class TrimMode { kFromStart, kFromEnd };
  void TrimFrames(int frames_to_trim, TrimMode mode);

  const SampleFormat sample_format_;
  const ChannelLayout channel_layout_;
  const int channel_count_;
  int sample_rate_;
  int adjusted_frame_count_;
  const bool end_of_stream_;
  base::TimeDelta timestamp_;
  base::TimeDelta duration_;

  // Contiguous block of channel data.
  size_t data_size_ = 0;
  std::unique_ptr<ExternalMemory> data_;

  // RAW_PTR_EXCLUSION: `raw_ptr` atomic operations can cause latency issues on
  // real-time audio threads.
  // For planar data, points to each channels data.
  RAW_PTR_EXCLUSION std::vector<base::span<uint8_t>> channel_spans_;

  // Allows recycling of memory data to avoid repeated allocations.
  scoped_refptr<AudioBufferMemoryPool> pool_;
};

// Basic memory pool for reusing AudioBuffer internal memory to avoid thrashing.
//
// The pool is managed in a last-in-first-out manner, returned buffers are put
// at the back of the queue. When a new buffer is requested by AudioBuffer, we
// will scan from the front to find a matching buffer. All non-matching buffers
// are dropped. The assumption is that when we reach steady-state all buffers
// will have the same sized allocation. At most the pool will be equal in size
// to the maximum number of concurrent AudioBuffer instances.
//
// Each AudioBuffer instance created with an AudioBufferMemoryPool will take a
// ref on the pool instance so that it may return buffers in the future.
class MEDIA_EXPORT AudioBufferMemoryPool
    : public base::RefCountedThreadSafe<AudioBufferMemoryPool> {
 public:
  REQUIRE_ADOPTION_FOR_REFCOUNTED_TYPE();

  AudioBufferMemoryPool();
  explicit AudioBufferMemoryPool(size_t alignment);
  AudioBufferMemoryPool(const AudioBufferMemoryPool&) = delete;
  AudioBufferMemoryPool& operator=(const AudioBufferMemoryPool&) = delete;

  size_t GetPoolSizeForTesting();
  size_t GetChannelAlignment() const { return alignment_; }

  class ExternalMemoryFromPool : public AudioBuffer::ExternalMemory {
   public:
    ExternalMemoryFromPool(scoped_refptr<AudioBufferMemoryPool> pool,
                           base::AlignedHeapArray<uint8_t> memory);
    ExternalMemoryFromPool(ExternalMemoryFromPool&&);
    ~ExternalMemoryFromPool() override;

   private:
    friend class AudioBufferMemoryPool;

    base::AlignedHeapArray<uint8_t> memory_;
    scoped_refptr<AudioBufferMemoryPool> pool_;
  };

 private:
  friend class AudioBuffer;
  friend class base::RefCountedThreadSafe<AudioBufferMemoryPool>;

  ~AudioBufferMemoryPool();

  std::unique_ptr<ExternalMemoryFromPool> CreateBuffer(size_t size);
  void ReturnBuffer(ExternalMemoryFromPool memory);

  const size_t alignment_;
  base::Lock entry_lock_;
  std::list<ExternalMemoryFromPool> entries_ GUARDED_BY(entry_lock_);
};

}  // namespace media

#endif  // MEDIA_BASE_AUDIO_BUFFER_H_
