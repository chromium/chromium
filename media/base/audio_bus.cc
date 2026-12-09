// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/audio_bus.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <limits>
#include <ranges>
#include <utility>

#include "base/bits.h"
#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/memory/aligned_memory.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/process/memory.h"
#include "media/base/audio_parameters.h"
#include "media/base/limits.h"
#include "media/base/vector_math.h"

namespace media {

// Returns `frames` rounded up to the nearest number which allows full rows of
// SIMD instructions.
constexpr static size_t AlignFramesUp(size_t frames) {
  static_assert(AudioBus::kChannelAlignment % sizeof(float) == 0);
  constexpr size_t kAlignmentFrames =
      AudioBus::kChannelAlignment / sizeof(float);
  return base::bits::AlignUp(frames, kAlignmentFrames);
}

// In order to guarantee that the memory block for each channel starts at an
// aligned address when splitting a contiguous block of memory into one block
// per channel, we may have to make these blocks larger than otherwise needed.
// We do this by allocating space for potentially more frames than requested.
// This method returns the required size for the contiguous memory block
// in bytes, using CheckedNumeric to detect potential arithmetic overflow.
constexpr static base::CheckedNumeric<size_t> CalculateMemorySizeInternal(
    int channels,
    size_t frames) {
  return base::CheckedNumeric<size_t>(channels) * AlignFramesUp(frames) *
         sizeof(float);
}

constexpr static bool IsValidChannelCount(int channels) {
  CHECK_GT(channels, 0);
  return base::checked_cast<size_t>(channels) <=
         static_cast<size_t>(limits::kMaxChannels);
}

AudioBus::AudioBus(int channels, int frames, bool is_bitstream_format)
    : is_bitstream_format_(is_bitstream_format),
      channels_(channels),
      frames_(base::checked_cast<size_t>(frames)) {
  CHECK(IsValidChannelCount(channels));
  CHECK(frames_);

  // Over-allocate memory to make sure each channel can start at an aligned
  // location.
  size_t total_samples = channels * AlignFramesUp(frames_);

  data_ =
      base::AlignedUninit<float>(total_samples, AudioBus::kChannelAlignment);

  if (is_bitstream_format_) {
    reserved_memory_ =
        base::as_writable_bytes(base::allow_nonunique_obj, data_.as_span());
  } else {
    BuildChannelData(channels, data_);
  }
}

AudioBus::AudioBus(int channels,
                   int frames,
                   base::span<float> data,
                   bool is_bitstream_format)
    : is_bitstream_format_(is_bitstream_format),
      channels_(channels),
      frames_(base::checked_cast<size_t>(frames)) {
  CHECK(IsValidChannelCount(channels));
  CHECK(frames_);

  // Since |data| may have come from an external source, ensure it's valid.
  CHECK(!data.empty());
  CHECK(IsAligned(data));
  // `data` must be at least CalculateMemorySizeInternal(), per interface
  // contract.
  CHECK_GE(data.size_bytes(), CalculateMemorySize(channels, frames_));

  if (is_bitstream_format_) {
    reserved_memory_ =
        base::as_writable_byte_span(base::allow_nonunique_obj, data);
  } else {
    BuildChannelData(channels, data);
  }
}

AudioBus::AudioBus(int channels)
    : channel_data_(channels), channels_(channels), is_wrapper_(true) {
  CHECK(IsValidChannelCount(channels));
}

AudioBus::~AudioBus() {
  if (wrapped_data_deleter_cb_) {
    std::move(wrapped_data_deleter_cb_).Run();
  }
}

std::unique_ptr<AudioBus> AudioBus::Create(int channels, int frames) {
  return base::WrapUnique(
      new AudioBus(channels, frames, /*is_bitstream_format=*/false));
}

std::unique_ptr<AudioBus> AudioBus::CreateBitstream(int channels, int frames) {
  return base::WrapUnique(
      new AudioBus(channels, frames, /*is_bitstream_format=*/true));
}

std::unique_ptr<AudioBus> AudioBus::Create(const AudioParameters& params) {
  return base::WrapUnique(new AudioBus(params.channels(),
                                       params.frames_per_buffer(),
                                       params.IsBitstreamFormat()));
}

std::unique_ptr<AudioBus> AudioBus::TryCreate(int channels, int frames) {
  if (channels <= 0 || !IsValidChannelCount(channels) || frames <= 0) {
    return nullptr;
  }

  const auto buffer_size =
      CalculateMemorySizeInternal(channels, static_cast<size_t>(frames));
  const auto allocation_size = buffer_size + (AudioBus::kChannelAlignment - 1);
  if (!allocation_size.IsValid()) {
    return nullptr;
  }

  const size_t alloc_bytes = allocation_size.ValueOrDie();
  void* raw_data = nullptr;
  if (!base::UncheckedMalloc(alloc_bytes, &raw_data) || !raw_data) {
    return nullptr;
  }

  const uintptr_t raw_addr = reinterpret_cast<uintptr_t>(raw_data);
  const uintptr_t aligned_addr =
      base::bits::AlignUp(raw_addr, AudioBus::kChannelAlignment);
  const size_t alignment_offset = aligned_addr - raw_addr;
  const size_t buf_bytes = buffer_size.ValueOrDie();

  // SAFETY: `raw_data` points to `alloc_bytes` from UncheckedMalloc.
  // `alignment_offset` is at most `kChannelAlignment - 1`, and
  // `alloc_bytes == buf_bytes + (kChannelAlignment - 1) >= alignment_offset +
  // buf_bytes`.
  auto aligned_byte_span =
      UNSAFE_BUFFERS(base::span(static_cast<uint8_t*>(raw_data), alloc_bytes)
                         .subspan(alignment_offset, buf_bytes));
  auto aligned_span = base::subtle::reinterpret_span<float>(aligned_byte_span);

  auto bus = CreateWrapper(channels);
  bus->set_frames(frames);
  const size_t aligned_frames = AlignFramesUp(static_cast<size_t>(frames));
  for (int i = 0; i < channels; ++i) {
    bus->SetChannelData(i, aligned_span.subspan(i * aligned_frames,
                                                static_cast<size_t>(frames)));
  }
  bus->SetWrappedDataDeleter(base::BindOnce(&base::UncheckedFree, raw_data));
  return bus;
}

std::unique_ptr<AudioBus> AudioBus::TryCreate(const AudioParameters& params) {
  if (!params.IsValid() || params.IsBitstreamFormat()) {
    return nullptr;
  }
  return TryCreate(params.channels(), params.frames_per_buffer());
}

std::unique_ptr<AudioBus> AudioBus::CreateWrapper(int channels) {
  return base::WrapUnique(new AudioBus(channels));
}

std::unique_ptr<AudioBus> AudioBus::WrapMemory(int channels,
                                               int frames,
                                               base::span<float> data) {
  // |data| must be aligned by AudioBus::kChannelAlignment.
  CHECK(IsAligned(data));
  return base::WrapUnique(
      new AudioBus(channels, frames, data, /*is_bitstream_format=*/false));
}

std::unique_ptr<AudioBus> AudioBus::WrapMemory(const AudioParameters& params,
                                               base::span<uint8_t> data) {
  CHECK(IsAligned(data.data()));
  return WrapMemory(params, base::subtle::reinterpret_span<float>(data));
}

std::unique_ptr<AudioBus> AudioBus::WrapMemory(const AudioParameters& params,
                                               base::span<float> data) {
  return base::WrapUnique(new AudioBus(params.channels(),
                                       params.frames_per_buffer(), data,
                                       params.IsBitstreamFormat()));
}

void AudioBus::SetChannelData(int channel, Channel data) {
  CHECK(is_wrapper_);

  // Make sure `set_frames()` was called first.
  CHECK(frames_);
  CHECK_EQ(data.size(), frames_);

  CHECK_GE(channel, 0);
  CHECK_LT(static_cast<size_t>(channel), channel_data_.size());
  CHECK(IsAligned(data));
  channel_data_[channel] = data;
}

void AudioBus::SetAllChannels(const ChannelVector& channels) {
  CHECK(is_wrapper_);

  // Make sure `set_frames()` was called first.
  CHECK(frames_);

  CHECK(!channels.empty());
  CHECK_EQ(channels.size(), channel_data_.size());

  for (auto channel : channels) {
    CHECK(IsAligned(channel));
    CHECK_EQ(channel.size(), frames_);
  }

  channel_data_ = channels;
}

void AudioBus::set_frames(int frames) {
  CHECK(is_wrapper_);
  frames_ = base::checked_cast<size_t>(frames);
}

void AudioBus::SetWrappedDataDeleter(base::OnceClosure deleter) {
  CHECK(is_wrapper_);
  CHECK(!wrapped_data_deleter_cb_);
  wrapped_data_deleter_cb_ = std::move(deleter);
}

void AudioBus::SetBitstreamSize(size_t data_size) {
  CHECK(is_bitstream_format_);
  bitstream_data_ = reserved_memory_.first(data_size);
}

int AudioBus::GetBitstreamFrames() const {
  CHECK(is_bitstream_format_);
  return bitstream_frames_;
}

void AudioBus::SetBitstreamFrames(size_t frames) {
  CHECK(is_bitstream_format_);
  bitstream_frames_ = frames;
}

void AudioBus::ZeroFramesPartial(int start, int count) {
  CHECK(!is_bitstream_format_);

  // TODO(crbug.com/373960632): Update the parameters to be `size_t`.
  size_t start_frame = base::checked_cast<size_t>(start);
  size_t frames = base::checked_cast<size_t>(count);

  if (!frames) {
    // Nothing to do.
    return;
  }

  // Use std::fill_n on the raw pointer rather than std::ranges::fill on
  // base::span because libc++'s std::ranges::fill does not unwrap
  // CheckedContiguousIterator to a raw pointer for memset lowering.
  for (auto channel : channel_data_) {
    auto slice = channel.subspan(start_frame, frames);
    std::fill_n(slice.data(), slice.size(), 0.0f);
  }
}

void AudioBus::ZeroFrames(int frames) {
  CHECK(!is_bitstream_format_);

  ZeroFramesPartial(0, frames);
}

void AudioBus::Zero() {
  if (is_bitstream_format_) {
    ZeroBitstream();
    return;
  }

  ZeroFrames(frames_);
}

void AudioBus::ZeroBitstream() {
  CHECK(is_bitstream_format_);
  SetBitstreamSize(0u);
  SetBitstreamFrames(0u);
}

bool AudioBus::AreFramesZero() const {
  CHECK(!is_bitstream_format_);
  for (Channel channel : channel_data_) {
    if (std::ranges::any_of(channel, [](float frame) { return frame != 0; })) {
      return false;
    }
  }
  return true;
}

// static
size_t AudioBus::CalculateMemorySize(const AudioParameters& params) {
  return CalculateMemorySizeInternal(
             params.channels(),
             base::checked_cast<size_t>(params.frames_per_buffer()))
      .ValueOrDie();
}

// static
size_t AudioBus::CalculateMemorySize(int channels, int frames) {
  return CalculateMemorySizeInternal(channels,
                                     base::checked_cast<size_t>(frames))
      .ValueOrDie();
}

// static
bool AudioBus::IsAligned(void* ptr) {
  return base::IsAligned(ptr, kChannelAlignment);
}

// static
bool AudioBus::IsAligned(base::span<float> span) {
  return IsAligned(span.data());
}

void AudioBus::BuildChannelData(int channels, base::span<float> data) {
  CHECK(!is_bitstream_format_);
  CHECK(frames_);
  CHECK(IsValidChannelCount(channels));
  CHECK_GE(data.size_bytes(), CalculateMemorySize(channels, frames_));
  CHECK(IsAligned(data));
  CHECK(channel_data_.empty());

  // Initialize |channel_data_| with pointers into |data|.
  channel_data_.reserve(channels);
  const size_t frames_per_channel = AlignFramesUp(frames_);

  for (int i = 0; i < channels; ++i) {
    // We might have over-allocated memory for alignment purposes, but we only
    // want to expose the first `frames_`.
    channel_data_.push_back(data.subspan(i * frames_per_channel, frames_));
    CHECK(IsAligned(channel_data_.back().data()));
  }
}

void AudioBus::CopyTo(AudioBus* dest) const {
  CHECK_EQ(is_bitstream_format_, dest->is_bitstream_format_);
  if (is_bitstream_format_) {
    dest->SetBitstreamSize(bitstream_data_.size());
    dest->SetBitstreamFrames(bitstream_frames_);

    dest->bitstream_data().copy_from_nonoverlapping(bitstream_data_);
    return;
  }

  CopyPartialFramesTo(0, frames(), 0, dest);
}

void AudioBus::CopyAndClipTo(AudioBus* dest) const {
  CHECK(!is_bitstream_format_);
  CHECK_EQ(channels(), dest->channels());
  CHECK_LE(frames(), dest->frames());
  for (auto [src_ch, dest_ch] :
       std::views::zip(channel_data_, dest->AllChannels())) {
    vector_math::FCLAMP(src_ch, dest_ch);
  }
}

void AudioBus::CopyPartialFramesTo(int source_start_frame,
                                   int frame_count,
                                   int dest_start_frame,
                                   AudioBus* dest) const {
  CHECK(!is_bitstream_format_);
  CHECK_EQ(channels(), dest->channels());

  const size_t source_offset = base::checked_cast<size_t>(source_start_frame);
  const size_t dest_offset = base::checked_cast<size_t>(dest_start_frame);
  const size_t count = base::checked_cast<size_t>(frame_count);

  for (auto [src_channel, dest_channel] :
       std::views::zip(AllChannels(), dest->AllChannels())) {
    dest_channel.subspan(dest_offset, count)
        .copy_from_nonoverlapping(src_channel.subspan(source_offset, count));
  }
}

void AudioBus::Scale(float volume) {
  CHECK(!is_bitstream_format_);
  if (volume > 0 && volume != 1) {
    for (auto channel : channel_data_) {
      vector_math::FMUL(channel, volume, channel);
    }
  } else if (volume == 0) {
    Zero();
  }
}

void AudioBus::SwapChannels(int a, int b) {
  CHECK(!is_bitstream_format_);
  DCHECK(a < channels() && a >= 0);
  DCHECK(b < channels() && b >= 0);
  DCHECK_NE(a, b);
  std::swap(channel_data_[a], channel_data_[b]);
}

const AudioBus::ChannelVector& AudioBus::AllChannels() const {
  CHECK(!is_bitstream_format_);
  return channel_data_;
}

}  // namespace media
