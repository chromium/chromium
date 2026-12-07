// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromecast/media/base/cast_decoder_buffer_impl.h"

namespace chromecast {
namespace media {

CastDecoderBufferImpl::CastDecoderBufferImpl(size_t size, StreamId stream_id)
    : stream_id_(stream_id), data_(base::HeapArray<uint8_t>::WithSize(size)) {}

CastDecoderBufferImpl::CastDecoderBufferImpl(size_t size)
    : CastDecoderBufferImpl(size, kPrimary) {}

CastDecoderBufferImpl::CastDecoderBufferImpl(StreamId stream_id)
    : stream_id_(stream_id), end_of_stream_(true) {}

CastDecoderBufferImpl::~CastDecoderBufferImpl() = default;

// static
scoped_refptr<CastDecoderBufferImpl> CastDecoderBufferImpl::CreateEOSBuffer() {
  return CreateEOSBuffer(kPrimary);
}

// static
scoped_refptr<CastDecoderBufferImpl> CastDecoderBufferImpl::CreateEOSBuffer(
    StreamId stream_id) {
  return base::WrapRefCounted(new CastDecoderBufferImpl(stream_id));
}

StreamId CastDecoderBufferImpl::stream_id() const {
  return stream_id_;
}

int64_t CastDecoderBufferImpl::timestamp() const {
  CHECK(!end_of_stream(), base::NotFatalUntil::M163);
  return timestamp_.InMicroseconds();
}

void CastDecoderBufferImpl::set_timestamp(base::TimeDelta timestamp) {
  CHECK(!end_of_stream(), base::NotFatalUntil::M163);
  timestamp_ = timestamp;
}

const uint8_t* CastDecoderBufferImpl::data() const {
  CHECK(!end_of_stream(), base::NotFatalUntil::M163);
  return data_.data();
}

uint8_t* CastDecoderBufferImpl::writable_data() const {
  CHECK(!end_of_stream(), base::NotFatalUntil::M163);
  return const_cast<uint8_t*>(data_.data());
}

size_t CastDecoderBufferImpl::data_size() const {
  CHECK(!end_of_stream(), base::NotFatalUntil::M163);
  return data_.size();
}

base::span<const uint8_t> CastDecoderBufferImpl::data_span() const {
  CHECK(!end_of_stream(), base::NotFatalUntil::M163);
  return data_.as_span();
}

base::span<uint8_t> CastDecoderBufferImpl::writable_span() {
  CHECK(!end_of_stream(), base::NotFatalUntil::M163);
  return data_.as_span();
}

const CastDecryptConfig* CastDecoderBufferImpl::decrypt_config() const {
  return nullptr;
}

bool CastDecoderBufferImpl::end_of_stream() const {
  return end_of_stream_;
}

bool CastDecoderBufferImpl::is_key_frame() const {
  return false;
}

}  // namespace media
}  // namespace chromecast
