// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/decoder_buffer.h"

#include <sstream>
#include <variant>

#include "base/containers/heap_array.h"
#include "base/debug/alias.h"
#include "base/memory/scoped_refptr.h"
#include "base/not_fatal_until.h"
#include "base/strings/stringprintf.h"
#include "base/types/pass_key.h"
#include "media/base/subsample_entry.h"

namespace media {

namespace {

template <class T>
class ExternalSharedMemoryAdapter : public DecoderBuffer::ExternalMemory {
 public:
  explicit ExternalSharedMemoryAdapter(T mapping)
      : mapping_(std::move(mapping)) {}

  const base::span<const uint8_t> Span() const override {
    return mapping_.template GetMemoryAsSpan<const uint8_t>();
  }

 private:
  T mapping_;
};

}  // namespace

DecoderBuffer::DecoderBuffer(size_t size)
    : data_(base::HeapArray<uint8_t>::Uninit(size)) {}

DecoderBuffer::DecoderBuffer(base::span<const uint8_t> data)
    : data_(base::HeapArray<uint8_t>::CopiedFrom(data)) {}

DecoderBuffer::DecoderBuffer(base::HeapArray<uint8_t> data)
    : data_(std::move(data)) {}

DecoderBuffer::DecoderBuffer(std::unique_ptr<ExternalMemory> external_memory)
    : external_memory_(std::move(external_memory)) {}

DecoderBuffer::DecoderBuffer(DecoderBufferType decoder_buffer_type,
                             std::optional<ConfigVariant> next_config)
    : is_end_of_stream_(decoder_buffer_type ==
                        DecoderBufferType::kEndOfStream) {
  if (next_config) {
    DCHECK(end_of_stream());
    side_data_ = std::make_unique<DecoderBufferSideData>();
    side_data_->next_config = std::move(next_config);
  }
}

DecoderBuffer::DecoderBuffer(base::PassKey<DecoderBuffer>,
                             base::span<const uint8_t> data)
    : DecoderBuffer(std::move(data)) {}

DecoderBuffer::DecoderBuffer(base::PassKey<DecoderBuffer>,
                             base::HeapArray<uint8_t> data)
    : DecoderBuffer(std::move(data)) {}

DecoderBuffer::DecoderBuffer(base::PassKey<DecoderBuffer>,
                             std::unique_ptr<ExternalMemory> external_memory)
    : DecoderBuffer(std::move(external_memory)) {}

DecoderBuffer::DecoderBuffer(base::PassKey<DecoderBuffer>,
                             DecoderBufferType decoder_buffer_type,
                             std::optional<ConfigVariant> next_config)
    : DecoderBuffer(decoder_buffer_type, std::move(next_config)) {}

DecoderBuffer::~DecoderBuffer() = default;

// static
scoped_refptr<DecoderBuffer> DecoderBuffer::CopyFrom(
    base::span<const uint8_t> data) {
  return base::MakeRefCounted<DecoderBuffer>(base::PassKey<DecoderBuffer>(),
                                             data);
}

// static
scoped_refptr<DecoderBuffer> DecoderBuffer::FromArray(
    base::HeapArray<uint8_t> data) {
  return base::MakeRefCounted<DecoderBuffer>(base::PassKey<DecoderBuffer>(),
                                             std::move(data));
}

// static
scoped_refptr<DecoderBuffer> DecoderBuffer::FromSharedMemoryRegion(
    base::UnsafeSharedMemoryRegion region,
    uint64_t offset,
    size_t size) {
  if (size == 0) {
    return nullptr;
  }

  auto mapping = region.MapAt(offset, size);
  if (!mapping.IsValid()) {
    return nullptr;
  }

  return FromExternalMemory(
      std::make_unique<
          ExternalSharedMemoryAdapter<base::WritableSharedMemoryMapping>>(
          std::move(mapping)));
}

// static
scoped_refptr<DecoderBuffer> DecoderBuffer::FromSharedMemoryRegion(
    base::ReadOnlySharedMemoryRegion region,
    uint64_t offset,
    size_t size) {
  if (size == 0) {
    return nullptr;
  }
  auto mapping = region.MapAt(offset, size);
  if (!mapping.IsValid()) {
    return nullptr;
  }

  return FromExternalMemory(
      std::make_unique<
          ExternalSharedMemoryAdapter<base::ReadOnlySharedMemoryMapping>>(
          std::move(mapping)));
}

// static
scoped_refptr<DecoderBuffer> DecoderBuffer::FromExternalMemory(
    std::unique_ptr<ExternalMemory> external_memory) {
  DCHECK(external_memory);
  if (external_memory->Span().empty()) {
    return nullptr;
  }
  return base::MakeRefCounted<DecoderBuffer>(base::PassKey<DecoderBuffer>(),
                                             std::move(external_memory));
}

// static
scoped_refptr<DecoderBuffer> DecoderBuffer::CreateEOSBuffer(
    std::optional<ConfigVariant> next_config) {
  if (next_config) {
    std::visit([](auto&& config_type) { CHECK(config_type.IsValidConfig()); },
               *next_config);
  }
  return base::MakeRefCounted<DecoderBuffer>(base::PassKey<DecoderBuffer>(),
                                             DecoderBufferType::kEndOfStream,
                                             std::move(next_config));
}

// static
bool DecoderBuffer::DoSubsamplesMatch(const DecoderBuffer& buffer) {
  // If buffer is at end of stream, no subsamples to verify
  if (buffer.end_of_stream()) {
    return true;
  }

  // If stream is unencrypted, we do not have to verify subsamples size.
  if (!buffer.is_encrypted()) {
    return true;
  }

  const auto& subsamples = buffer.decrypt_config()->subsamples();
  if (subsamples.empty()) {
    return true;
  }
  return VerifySubsamplesMatchSize(subsamples, buffer.size());
}

void DecoderBuffer::set_discard_padding(const DiscardPadding& discard_padding) {
  CHECK(!end_of_stream());
  if (!side_data_ && discard_padding == DiscardPadding()) {
    return;
  }
  WritableSideData().discard_padding = discard_padding;
}

DecoderBufferSideData& DecoderBuffer::WritableSideData() {
  CHECK(!end_of_stream());
  if (!side_data()) {
    side_data_ = std::make_unique<DecoderBufferSideData>();
  }
  return *side_data_;
}

void DecoderBuffer::set_side_data(
    std::unique_ptr<DecoderBufferSideData> side_data) {
  CHECK(!end_of_stream());
  side_data_ = std::move(side_data);
}

bool DecoderBuffer::MatchesMetadataForTesting(
    const DecoderBuffer& buffer) const {
  if (end_of_stream() != buffer.end_of_stream()) {
    return false;
  }

  // Note: We use `side_data_` directly to avoid CHECKs for EOS buffers.
  if (side_data_ && !side_data_->Matches(*buffer.side_data_)) {
    return false;
  }

  // None of the following methods may be called on an EOS buffer.
  if (end_of_stream()) {
    return true;
  }

  if (timestamp() != buffer.timestamp() || duration() != buffer.duration() ||
      is_key_frame() != buffer.is_key_frame()) {
    return false;
  }

  if ((decrypt_config() == nullptr) != (buffer.decrypt_config() == nullptr))
    return false;

  return decrypt_config() ? decrypt_config()->Matches(*buffer.decrypt_config())
                          : true;
}

void DecoderBuffer::CopyMetadataClearBufferFrom(const DecoderBuffer& source) {
  // EOS buffers are immutable, we shouldn't copy them.
  CHECK(!end_of_stream());
  CHECK(!source.end_of_stream());

  // Destination buffer must not have DecryptConfig (decrypted buffer is clear).
  CHECK(!decrypt_config());

  if (source.side_data()) {
    set_side_data(source.side_data()->Clone());
  } else {
    set_side_data(nullptr);
  }
  set_timestamp(source.timestamp());
  set_duration(source.duration());
  set_is_key_frame(source.is_key_frame());
}

bool DecoderBuffer::MatchesForTesting(const DecoderBuffer& buffer) const {
  if (!MatchesMetadataForTesting(buffer))  // IN-TEST
    return false;

  // It is illegal to call any member function if eos is true.
  if (end_of_stream())
    return true;

  CHECK(!buffer.end_of_stream());
  return base::span(*this) == base::span(buffer);
}

std::string DecoderBuffer::AsHumanReadableString(bool verbose) const {
  if (end_of_stream()) {
    if (!next_config()) {
      return "EOS";
    }

    std::string config;
    const auto nc = next_config().value();
    if (const auto* ac = std::get_if<media::AudioDecoderConfig>(&nc)) {
      config = ac->AsHumanReadableString();
    } else {
      config = std::get<media::VideoDecoderConfig>(nc).AsHumanReadableString();
    }

    return base::StringPrintf("EOS config=(%s)", config.c_str());
  }

  std::ostringstream s;

  s << "{timestamp=" << timestamp_.InMicroseconds()
    << " duration=" << duration_.InMicroseconds() << " size=" << size()
    << " is_key_frame=" << is_key_frame_
    << " encrypted=" << (decrypt_config_ != nullptr);

  if (verbose) {
    s << " side_data=" << !!side_data();
    if (side_data()) {
      s << " discard_padding (us)=("
        << side_data_->discard_padding.first.InMicroseconds() << ", "
        << side_data_->discard_padding.second.InMicroseconds() << ")";
    }
    if (decrypt_config_) {
      s << " decrypt_config=" << (*decrypt_config_);
    }
  }

  s << "}";

  return s.str();
}

void DecoderBuffer::set_timestamp(base::TimeDelta timestamp) {
  CHECK(!end_of_stream());
  timestamp_ = timestamp;
}

void DecoderBuffer::set_duration(base::TimeDelta duration) {
  DCHECK(!end_of_stream());
  // Report invalid durations from release builds before making them fatal.
  // Untrusted input must be validated by callers, see crbug.com/588533912.
  CHECK(duration == kNoTimestamp ||
            (duration >= base::TimeDelta() && duration != kInfiniteDuration),
        base::NotFatalUntil::M164)
      << duration.InSecondsF();
  duration_ = duration;
}

size_t DecoderBuffer::GetMemoryUsage() const {
  size_t memory_usage = sizeof(DecoderBuffer);

  if (end_of_stream()) {
    return memory_usage;
  }

  memory_usage += size();

  // Side data may be added after construction (e.g, timed metadata attached by
  // FFmpegDemuxer), so only fields that do not change are counted here. Callers
  // that cache this value rely on it.
  if (side_data()) {
    memory_usage += sizeof(decltype(side_data_->spatial_layers)::value_type) *
                    side_data_->spatial_layers.capacity();
    memory_usage += side_data_->alpha_data.size();
  }
  if (decrypt_config_) {
    memory_usage += sizeof(DecryptConfig);
    memory_usage += decrypt_config_->key_id().capacity();
    memory_usage += decrypt_config_->iv().capacity();
    memory_usage +=
        sizeof(SubsampleEntry) * decrypt_config_->subsamples().capacity();
  }

  return memory_usage;
}

DecoderBuffer::UnownedExternalMemory::UnownedExternalMemory(
    base::span<const uint8_t> span)
    : span_(span) {}

const base::span<const uint8_t> DecoderBuffer::UnownedExternalMemory::Span()
    const {
  return span_;
}

}  // namespace media
