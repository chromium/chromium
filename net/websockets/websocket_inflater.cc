// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/websockets/websocket_inflater.h"

#include <string.h>

#include <algorithm>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/numerics/checked_math.h"
#include "base/numerics/safe_conversions.h"
#include "base/timer/elapsed_timer.h"
#include "net/base/features.h"
#include "net/base/io_buffer.h"
#include "third_party/rust/libz_rs_sys/libz_rs_sys.h"
#include "third_party/zlib/zlib.h"

namespace net {

namespace {

class ShrinkableIOBufferWithSize : public IOBufferWithSize {
 public:
  explicit ShrinkableIOBufferWithSize(size_t size) : IOBufferWithSize(size) {}

  void Shrink(int new_size) {
    // The `checked_cast` addresses the < 0 case.
    CHECK_LE(new_size, size());
    SetSpan(first(base::checked_cast<size_t>(new_size)));
  }

 private:
  ~ShrinkableIOBufferWithSize() override = default;
};

}  // namespace

WebSocketInflater::WebSocketInflater()
    : input_queue_(kDefaultInputIOBufferCapacity),
      output_buffer_(kDefaultBufferCapacity) {}

WebSocketInflater::WebSocketInflater(size_t input_queue_capacity,
                                     size_t output_buffer_capacity)
    : input_queue_(input_queue_capacity),
      output_buffer_(output_buffer_capacity) {
  DCHECK_GT(input_queue_capacity, 0u);
  DCHECK_GT(output_buffer_capacity, 0u);
}

bool WebSocketInflater::Initialize(int window_bits) {
  DCHECK_LE(8, window_bits);
  DCHECK_GE(15, window_bits);
  use_rust_zlib_ =
      base::FeatureList::IsEnabled(features::kRustZlibInWebSockets);
  stream_ = std::make_unique<z_stream>();
  *stream_ = z_stream{};
  int result = use_rust_zlib_ ? Cr_z_rs_inflateInit2_(
                                    stream_.get(), -window_bits, ZLIB_VERSION,
                                    static_cast<int>(sizeof(z_stream)))
                              : inflateInit2(stream_.get(), -window_bits);
  CHECK_NE(Z_VERSION_ERROR, result);
  if (result != Z_OK) {
    if (use_rust_zlib_) {
      Cr_z_rs_inflateEnd(stream_.get());
    } else {
      inflateEnd(stream_.get());
    }
    stream_.reset();
    return false;
  }
  return true;
}

WebSocketInflater::~WebSocketInflater() {
  if (stream_) {
    if (use_rust_zlib_) {
      Cr_z_rs_inflateEnd(stream_.get());
    } else {
      inflateEnd(stream_.get());
    }
    stream_.reset();
  }
}

bool WebSocketInflater::AddBytes(base::span<const uint8_t> data) {
  if (data.empty()) {
    return true;
  }

  if (!input_queue_.IsEmpty()) {
    // choked
    input_queue_.Push(data);
    return true;
  }

  int result = InflateWithFlush(data);
  if (!data.empty()) {
    input_queue_.Push(data);
  }

  return CheckResult(result);
}

bool WebSocketInflater::Finish() {
  return AddBytes(base::byte_span_from_cstring("\x00\x00\xff\xff"));
}

scoped_refptr<IOBufferWithSize> WebSocketInflater::GetOutput(size_t size) {
  auto buffer = base::MakeRefCounted<ShrinkableIOBufferWithSize>(size);
  size_t num_bytes_copied = 0;

  while (num_bytes_copied < size && output_buffer_.Size() > 0) {
    size_t num_bytes_to_copy =
        std::min(output_buffer_.Size(), size - num_bytes_copied);
    output_buffer_.Read(
        buffer->span().subspan(num_bytes_copied, num_bytes_to_copy));
    num_bytes_copied += num_bytes_to_copy;
    int result = InflateChokedInput();
    if (!CheckResult(result)) {
      return nullptr;
    }
  }
  buffer->Shrink(num_bytes_copied);
  return buffer;
}

int WebSocketInflater::InflateWithFlush(base::span<const uint8_t>& input) {
  int result = Inflate(input, Z_NO_FLUSH);
  if (result != Z_OK && result != Z_BUF_ERROR) {
    return result;
  }

  if (CurrentOutputSize() > 0) {
    return result;
  }
  // CurrentOutputSize() == 0 means there is no data to be output,
  // so we should make sure it by using Z_SYNC_FLUSH.
  return Inflate(input, Z_SYNC_FLUSH);
}

int WebSocketInflater::Inflate(base::span<const uint8_t>& input, int flush) {
  int result = Z_BUF_ERROR;
  do {
    base::span<uint8_t> tail = output_buffer_.GetTail();
    if (tail.empty()) {
      break;
    }

    base::span<uint8_t> output = tail;
    result = Decompress(input, output, flush);
    const size_t bytes_written = tail.size() - output.size();
    output_buffer_.AdvanceTail(bytes_written);
    if (result == Z_STREAM_END) {
      // Received a block with BFINAL set to 1. Reset the decompression state.
      result = use_rust_zlib_ ? Cr_z_rs_inflateReset(stream_.get())
                              : inflateReset(stream_.get());
    } else if (bytes_written == 0) {
      break;
    }
  } while (result == Z_OK || result == Z_BUF_ERROR);
  return result;
}

int WebSocketInflater::InflateChokedInput() {
  if (input_queue_.IsEmpty()) {
    base::span<const uint8_t> no_input;
    return InflateWithFlush(no_input);
  }

  int result = Z_BUF_ERROR;
  while (!input_queue_.IsEmpty()) {
    base::span<const uint8_t> top = input_queue_.Top();
    base::span<const uint8_t> input = top;
    result = InflateWithFlush(input);
    input_queue_.Consume(top.size() - input.size());

    if (result != Z_OK && result != Z_BUF_ERROR)
      return result;

    if (!input.empty()) {
      // There are some data which are not consumed.
      break;
    }
  }
  return result;
}

int WebSocketInflater::Decompress(base::span<const uint8_t>& input,
                                  base::span<uint8_t>& output,
                                  int flush) {
  DCHECK(flush == Z_NO_FLUSH || flush == Z_SYNC_FLUSH);
  const base::ElapsedTimer timer;
  const size_t output_size = output.size();
  stream_->next_in =
      reinterpret_cast<Bytef*>(const_cast<uint8_t*>(input.data()));
  stream_->avail_in = base::checked_cast<uInt>(input.size());
  stream_->next_out = reinterpret_cast<Bytef*>(output.data());
  stream_->avail_out = base::checked_cast<uInt>(output.size());
  const int result = use_rust_zlib_ ? Cr_z_rs_inflate(stream_.get(), flush)
                                    : inflate(stream_.get(), flush);
  input = input.last(stream_->avail_in);
  output = output.last(stream_->avail_out);
  decompression_time_ += timer.Elapsed();
  decompressed_bytes_ += output_size - output.size();
  return result;
}

bool WebSocketInflater::CheckResult(int result) {
  if (result == Z_OK || result == Z_BUF_ERROR) {
    return true;
  }
  if (!zlib_error_) {
    zlib_error_ = result;
  }
  return false;
}

WebSocketInflater::OutputBuffer::OutputBuffer(size_t capacity)
    : capacity_(capacity),
      buffer_(capacity_ + 1)  // 1 for sentinel
{}

WebSocketInflater::OutputBuffer::~OutputBuffer() = default;

size_t WebSocketInflater::OutputBuffer::Size() const {
  return (tail_ + buffer_.size() - head_) % buffer_.size();
}

base::span<uint8_t> WebSocketInflater::OutputBuffer::GetTail() {
  return base::span(buffer_).subspan(
      tail_, std::min(capacity_ - Size(), buffer_.size() - tail_));
}

void WebSocketInflater::OutputBuffer::Read(base::span<uint8_t> dest) {
  DCHECK_LE(dest.size(), Size());

  if (tail_ < head_) {
    size_t num_bytes_to_copy = std::min(dest.size(), buffer_.size() - head_);
    auto first = dest.take_first(num_bytes_to_copy);
    first.copy_from(base::span(buffer_).subspan(head_, num_bytes_to_copy));
    AdvanceHead(num_bytes_to_copy);
  }

  if (dest.empty()) {
    return;
  }
  DCHECK_LE(head_, tail_);
  dest.copy_from(base::span(buffer_).subspan(head_, dest.size()));
  AdvanceHead(dest.size());
  return;
}

void WebSocketInflater::OutputBuffer::AdvanceHead(size_t advance) {
  DCHECK_LE(advance, Size());
  head_ = (head_ + advance) % buffer_.size();
}

void WebSocketInflater::OutputBuffer::AdvanceTail(size_t advance) {
  DCHECK_LE(advance + Size(), capacity_);
  tail_ = (tail_ + advance) % buffer_.size();
}

WebSocketInflater::InputQueue::InputQueue(size_t capacity)
    : capacity_(capacity) {}

WebSocketInflater::InputQueue::~InputQueue() = default;

base::span<const uint8_t> WebSocketInflater::InputQueue::Top() {
  DCHECK(!IsEmpty());
  if (buffers_.size() == 1) {
    return buffers_.front()->span().subspan(
        head_of_first_buffer_, tail_of_last_buffer_ - head_of_first_buffer_);
  }
  return buffers_.front()->span().subspan(head_of_first_buffer_,
                                          capacity_ - head_of_first_buffer_);
}

void WebSocketInflater::InputQueue::Push(base::span<const uint8_t> data) {
  while (!data.empty()) {
    if (IsEmpty() || tail_of_last_buffer_ == capacity_) {
      buffers_.push_back(base::MakeRefCounted<IOBufferWithSize>(capacity_));
      tail_of_last_buffer_ = 0;
    }
    TakeAndPushToLastBuffer(data);
  }
}

void WebSocketInflater::InputQueue::Consume(size_t size) {
  DCHECK(!IsEmpty());
  DCHECK_LE(size + head_of_first_buffer_, capacity_);

  head_of_first_buffer_ += size;
  if (head_of_first_buffer_ == capacity_) {
    buffers_.pop_front();
    head_of_first_buffer_ = 0;
  }
  if (buffers_.size() == 1 && head_of_first_buffer_ == tail_of_last_buffer_) {
    buffers_.pop_front();
    head_of_first_buffer_ = 0;
    tail_of_last_buffer_ = 0;
  }
}

void WebSocketInflater::InputQueue::TakeAndPushToLastBuffer(
    base::span<const uint8_t>& data) {
  DCHECK(!IsEmpty());
  size_t num_bytes_to_copy =
      std::min(data.size(), capacity_ - tail_of_last_buffer_);
  if (!num_bytes_to_copy) {
    return;
  }
  IOBufferWithSize* buffer = buffers_.back().get();
  buffer->span()
      .subspan(tail_of_last_buffer_, num_bytes_to_copy)
      .copy_from(data.take_first(num_bytes_to_copy));
  tail_of_last_buffer_ += num_bytes_to_copy;
}

}  // namespace net
