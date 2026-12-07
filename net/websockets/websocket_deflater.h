// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_WEBSOCKETS_WEBSOCKET_DEFLATER_H_
#define NET_WEBSOCKETS_WEBSOCKET_DEFLATER_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <vector>

#include "base/containers/circular_deque.h"
#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "net/base/net_export.h"

extern "C" struct z_stream_s;

namespace net {

class IOBufferWithSize;

class NET_EXPORT_PRIVATE WebSocketDeflater {
 public:
  enum ContextTakeOverMode {
    DO_NOT_TAKE_OVER_CONTEXT,
    TAKE_OVER_CONTEXT,
    NUM_CONTEXT_TAKEOVER_MODE_TYPES,
  };

  explicit WebSocketDeflater(ContextTakeOverMode mode);

  WebSocketDeflater(const WebSocketDeflater&) = delete;
  WebSocketDeflater& operator=(const WebSocketDeflater&) = delete;

  ~WebSocketDeflater();

  // Returns true if there is no error and false otherwise.
  // This function must be called exactly once before calling any of
  // following methods.
  // `window_bits` must be between 8 and 15 (both inclusive).
  bool Initialize(int window_bits);

  // Adds bytes to the compressor.
  // Returns true if there is no error and false otherwise.
  bool AddBytes(base::span<const uint8_t> data);

  // Flushes the current processing data.
  // Returns true if there is no error and false otherwise.
  bool Finish();

  // Pushes "\x00\x00\xff\xff" to the end of the buffer.
  void PushSyncMark();

  // Returns the current deflated output.
  // If the current output is larger than `size` bytes,
  // returns the first `size` bytes of the current output.
  // The returned bytes will be dropped from the current output and never be
  // returned thereafter.
  scoped_refptr<IOBufferWithSize> GetOutput(size_t size);

  // Returns the size of the current deflated output.
  size_t CurrentOutputSize() const { return buffer_.size(); }

  // Returns the return code of deflate() that made the compression fail, if it
  // failed.
  std::optional<int> zlib_error() const { return zlib_error_; }

  // Returns the total time spent in the compressor.
  base::TimeDelta compression_time() const { return compression_time_; }

  // Returns the total size of the data before compression.
  uint64_t uncompressed_bytes() const { return uncompressed_bytes_; }

  // Returns the total size of the deflated output returned by `GetOutput()`.
  uint64_t compressed_bytes() const { return compressed_bytes_; }

 private:
  void ResetContext();
  // Deflates `input` into `buffer_` until the compressor makes no progress.
  int Deflate(base::span<const uint8_t> input, int flush);
  // Calls `deflate()` once (with `libz-rs-sys` or //third_party/zlib), and
  // advances `input` and `output` past the consumed and written bytes.
  int Compress(base::span<const uint8_t>& input,
               base::span<uint8_t>& output,
               int flush);
  // Returns whether `result`, a return code of `Deflate()`, means that the
  // compressor consumed all its input and flushed what was requested, and
  // keeps the first error in `zlib_error_`.
  bool CheckResult(int result);

  // Whether `stream_` belongs to `libz-rs-sys` (from
  // `features::kRustZlibInWebSockets`) or //third_party/zlib.
  std::unique_ptr<z_stream_s> stream_;
  bool use_rust_zlib_ = false;
  ContextTakeOverMode mode_;
  base::circular_deque<uint8_t> buffer_;
  std::vector<uint8_t> fixed_buffer_;
  // true if bytes were added after last Finish().
  bool are_bytes_added_ = false;

  std::optional<int> zlib_error_;
  base::TimeDelta compression_time_;
  uint64_t uncompressed_bytes_ = 0;
  uint64_t compressed_bytes_ = 0;
};

}  // namespace net

#endif  // NET_WEBSOCKETS_WEBSOCKET_DEFLATER_H_
