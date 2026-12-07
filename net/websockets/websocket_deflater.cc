// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/websockets/websocket_deflater.h"

#include <string.h>

#include <algorithm>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/circular_deque.h"
#include "base/feature_list.h"
#include "base/numerics/safe_conversions.h"
#include "base/timer/elapsed_timer.h"
#include "net/base/features.h"
#include "net/base/io_buffer.h"
#include "third_party/rust/libz_rs_sys/libz_rs_sys.h"
#include "third_party/zlib/zlib.h"

namespace net {

WebSocketDeflater::WebSocketDeflater(ContextTakeOverMode mode) : mode_(mode) {}

WebSocketDeflater::~WebSocketDeflater() {
  if (stream_) {
    if (use_rust_zlib_) {
      Cr_z_rs_deflateEnd(stream_.get());
    } else {
      deflateEnd(stream_.get());
    }
    stream_.reset(nullptr);
  }
}

bool WebSocketDeflater::Initialize(int window_bits) {
  DCHECK(!stream_);

  DCHECK_LE(8, window_bits);
  DCHECK_GE(15, window_bits);

  // Upgrade window_bits = 8 to 9 because zlib is unable to compress at
  // window_bits = 8. Historically, zlib has silently increased the window size
  // during compression in this case, although this is no longer done for raw
  // deflate streams since zlib 1.2.9.
  //
  // Because of a zlib deflate quirk, back-references will not use the entire
  // range of 1 << window_bits, but will instead use a restricted range of (1 <<
  // window_bits) - 262. With an increased window_bits = 9, back-references will
  // be within a range of 250. These can still be decompressed with window_bits
  // = 8 and the 256-byte window used there.
  //
  // Both the requirement to do this upgrade and the ability to compress with
  // window_bits = 9 while expecting a decompressor to function with window_bits
  // = 8 are quite specific to zlib's particular deflate implementation, but not
  // specific to any particular inflate implementation. The deflate of the
  // `zlib-rs` crate (`features::kRustZlibInWebSockets`), a port of zlib-ng,
  // shares both.
  //
  // See https://crbug.com/691074
  window_bits = std::max(window_bits, 9);

  use_rust_zlib_ =
      base::FeatureList::IsEnabled(features::kRustZlibInWebSockets);
  stream_ = std::make_unique<z_stream>();
  *stream_ = z_stream{};
  // Use a negative value to compress a raw deflate stream.
  int result = use_rust_zlib_
                   ? Cr_z_rs_deflateInit2_(stream_.get(), Z_DEFAULT_COMPRESSION,
                                           Z_DEFLATED, -window_bits,
                                           8,  // default mem level
                                           Z_DEFAULT_STRATEGY, ZLIB_VERSION,
                                           static_cast<int>(sizeof(z_stream)))
                   : deflateInit2(stream_.get(), Z_DEFAULT_COMPRESSION,
                                  Z_DEFLATED, -window_bits,
                                  8,  // default mem level
                                  Z_DEFAULT_STRATEGY);
  CHECK_NE(Z_VERSION_ERROR, result);
  if (result != Z_OK) {
    if (use_rust_zlib_) {
      Cr_z_rs_deflateEnd(stream_.get());
    } else {
      deflateEnd(stream_.get());
    }
    stream_.reset();
    return false;
  }
  constexpr size_t kFixedBufferSize = 4096;
  fixed_buffer_.resize(kFixedBufferSize);
  return true;
}

bool WebSocketDeflater::AddBytes(base::span<const uint8_t> data) {
  if (data.empty()) {
    return true;
  }

  are_bytes_added_ = true;
  int result = Deflate(data, Z_NO_FLUSH);
  return CheckResult(result);
}

bool WebSocketDeflater::Finish() {
  if (!are_bytes_added_) {
    // Since consecutive calls of deflate with Z_SYNC_FLUSH and no input
    // lead to an error, we create and return the output for the empty input
    // manually.
    buffer_.push_back('\x00');
    ResetContext();
    return true;
  }

  int result = Deflate({}, Z_SYNC_FLUSH);
  // Deflate returning Z_BUF_ERROR means that it's successfully flushed and
  // blocked for input data.
  if (!CheckResult(result)) {
    ResetContext();
    return false;
  }
  // Remove 4 octets from the tail as the specification requires.
  if (CurrentOutputSize() < 4) {
    ResetContext();
    return false;
  }
  buffer_.resize(buffer_.size() - 4);
  ResetContext();
  return true;
}

void WebSocketDeflater::PushSyncMark() {
  DCHECK(!are_bytes_added_);
  auto span = base::byte_span_from_cstring("\x00\x00\xff\xff");
  buffer_.insert(buffer_.end(), span.begin(), span.end());
}

scoped_refptr<IOBufferWithSize> WebSocketDeflater::GetOutput(size_t size) {
  size_t length_to_copy = std::min(size, buffer_.size());
  base::circular_deque<uint8_t>::iterator begin = buffer_.begin();
  base::circular_deque<uint8_t>::iterator end = begin + length_to_copy;

  auto result = base::MakeRefCounted<IOBufferWithSize>(length_to_copy);
  std::copy(begin, end, result->data());
  buffer_.erase(begin, end);
  compressed_bytes_ += length_to_copy;
  return result;
}

void WebSocketDeflater::ResetContext() {
  if (mode_ == DO_NOT_TAKE_OVER_CONTEXT) {
    if (use_rust_zlib_) {
      Cr_z_rs_deflateReset(stream_.get());
    } else {
      deflateReset(stream_.get());
    }
  }
  are_bytes_added_ = false;
}

int WebSocketDeflater::Deflate(base::span<const uint8_t> input, int flush) {
  int result = Z_OK;
  do {
    base::span<uint8_t> output(fixed_buffer_);
    result = Compress(input, output, flush);
    size_t size = fixed_buffer_.size() - output.size();
    auto data = base::span(fixed_buffer_).first(size);
    buffer_.insert(buffer_.end(), data.begin(), data.end());
  } while (result == Z_OK);
  DCHECK(result != Z_BUF_ERROR || input.empty());
  return result;
}

int WebSocketDeflater::Compress(base::span<const uint8_t>& input,
                                base::span<uint8_t>& output,
                                int flush) {
  DCHECK(flush == Z_NO_FLUSH || flush == Z_SYNC_FLUSH);
  const base::ElapsedTimer timer;
  const size_t input_size = input.size();
  stream_->next_in =
      reinterpret_cast<Bytef*>(const_cast<uint8_t*>(input.data()));
  stream_->avail_in = base::checked_cast<uInt>(input.size());
  stream_->next_out = reinterpret_cast<Bytef*>(output.data());
  stream_->avail_out = base::checked_cast<uInt>(output.size());
  const int result = use_rust_zlib_ ? Cr_z_rs_deflate(stream_.get(), flush)
                                    : deflate(stream_.get(), flush);
  input = input.last(stream_->avail_in);
  output = output.last(stream_->avail_out);
  compression_time_ += timer.Elapsed();
  uncompressed_bytes_ += input_size - input.size();
  return result;
}

bool WebSocketDeflater::CheckResult(int result) {
  if (result == Z_BUF_ERROR) {
    return true;
  }
  if (!zlib_error_) {
    zlib_error_ = result;
  }
  return false;
}

}  // namespace net
