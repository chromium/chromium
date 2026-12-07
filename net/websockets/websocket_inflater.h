// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_WEBSOCKETS_WEBSOCKET_INFLATER_H_
#define NET_WEBSOCKETS_WEBSOCKET_INFLATER_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/containers/circular_deque.h"
#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "net/base/net_export.h"

extern "C" struct z_stream_s;

namespace net {

class IOBufferWithSize;

// WebSocketInflater uncompresses data compressed by DEFLATE algorithm.
class NET_EXPORT_PRIVATE WebSocketInflater {
 public:
  WebSocketInflater();
  // `input_queue_capacity` is a capacity for each contiguous block in the
  // input queue. The input queue can grow without limit.
  WebSocketInflater(size_t input_queue_capacity, size_t output_buffer_capacity);

  WebSocketInflater(const WebSocketInflater&) = delete;
  WebSocketInflater& operator=(const WebSocketInflater&) = delete;

  ~WebSocketInflater();

  // Returns true if there is no error.
  // `window_bits` must be between 8 and 15 (both inclusive).
  // This function must be called exactly once before calling any of the
  // following functions.
  bool Initialize(int window_bits);

  // Adds bytes from the given span `data` to the decompressor.
  // Returns true if there is no error.
  // If the size of the output data reaches the capacity of the output buffer,
  // the following input data will be "choked", i.e. stored in the input queue,
  // staying compressed.
  bool AddBytes(base::span<const uint8_t> data);

  // Completes decompression of a message by appending the 4-byte DEFLATE tail
  // block (0x00 0x00 0xff 0xff) per RFC 7692 Section 7.2.1, flushing remaining
  // decompressed output from the stream.
  // Returns true if there is no error.
  bool Finish();

  // Returns up to `size` bytes of the decompressed output.
  // Returns null if there is an inflation error.
  // The returned bytes will be dropped from the current output and never be
  // returned again.
  // If some input data is choked, calling this function may restart the
  // inflation process.
  // This means that even if you call `Finish()` and call `GetOutput()` with
  // size = `CurrentOutputSize()`, the inflater may have some remaining data.
  // To confirm the inflater emptiness, you should check whether
  // `CurrentOutputSize()` is zero.
  scoped_refptr<IOBufferWithSize> GetOutput(size_t size);

  // Returns the size of the current inflated output.
  size_t CurrentOutputSize() const { return output_buffer_.Size(); }

  // Returns the return code of inflate() that made the decompression fail, if
  // it failed.
  std::optional<int> zlib_error() const { return zlib_error_; }

  // Returns the total time spent in the decompressor.
  base::TimeDelta decompression_time() const { return decompression_time_; }

  // Returns the total size of the decompressed data.
  uint64_t decompressed_bytes() const { return decompressed_bytes_; }

  static constexpr size_t kDefaultBufferCapacity = 512;
  static constexpr size_t kDefaultInputIOBufferCapacity = 512;

 private:
  // Ring buffer with fixed capacity.
  class NET_EXPORT_PRIVATE OutputBuffer {
   public:
    explicit OutputBuffer(size_t capacity);
    ~OutputBuffer();

    size_t Size() const;
    // Returns a span representing the writable tail area.
    // A user can push data to the queue by writing the data to
    // the area returned by this function and calling AdvanceTail.
    base::span<uint8_t> GetTail();
    void Read(base::span<uint8_t> dest);
    void AdvanceTail(size_t advance);

   private:
    void AdvanceHead(size_t advance);

    const size_t capacity_;
    std::vector<uint8_t> buffer_;
    size_t head_ = 0;
    size_t tail_ = 0;
  };

  class InputQueue {
   public:
    // `capacity` is used for the capacity of each IOBuffer in this queue.
    // this queue itself can grow without limit.
    explicit InputQueue(size_t capacity);
    ~InputQueue();

    // Returns a span representing the first component of unconsumed data
    base::span<const uint8_t> Top();
    bool IsEmpty() const { return buffers_.empty(); }
    void Push(base::span<const uint8_t> data);
    // Consumes the topmost `size` bytes.
    // `size` must be less than or equal to the first buffer size.
    void Consume(size_t size);

   private:
    void TakeAndPushToLastBuffer(base::span<const uint8_t>& data);

    const size_t capacity_;
    size_t head_of_first_buffer_ = 0;
    size_t tail_of_last_buffer_ = 0;
    base::circular_deque<scoped_refptr<IOBufferWithSize>> buffers_;
  };

  // Inflates `input` like `Inflate()` with `Z_NO_FLUSH`, and then with
  // `Z_SYNC_FLUSH` if there is no output yet.
  int InflateWithFlush(base::span<const uint8_t>& input);
  // Inflates `input` into the output buffer until it is full or the
  // decompressor makes no progress, and advances `input` past the consumed
  // bytes. Resets the decompressor at the end of a deflate stream.
  int Inflate(base::span<const uint8_t>& input, int flush);
  int InflateChokedInput();
  // Calls `inflate()` once (with `libz-rs-sys` or //third_party/zlib), and
  // advances `input` and `output` past the consumed and written bytes.
  int Decompress(base::span<const uint8_t>& input,
                 base::span<uint8_t>& output,
                 int flush);
  // Returns whether `result`, a return code of `Inflate()`, isn't an error, and
  // keeps the first error in `zlib_error_`.
  bool CheckResult(int result);

  // Whether `stream_` belongs to `libz-rs-sys` (from
  // `features::kRustZlibInWebSockets`) or //third_party/zlib.
  std::unique_ptr<z_stream_s> stream_;
  bool use_rust_zlib_ = false;
  InputQueue input_queue_;
  OutputBuffer output_buffer_;

  std::optional<int> zlib_error_;
  base::TimeDelta decompression_time_;
  uint64_t decompressed_bytes_ = 0;
};

}  // namespace net

#endif  // NET_WEBSOCKETS_WEBSOCKET_INFLATER_H_
