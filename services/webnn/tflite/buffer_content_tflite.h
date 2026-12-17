// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_WEBNN_TFLITE_BUFFER_CONTENT_TFLITE_H_
#define SERVICES_WEBNN_TFLITE_BUFFER_CONTENT_TFLITE_H_

#include <cstdint>
#include <memory>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/aligned_memory.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "third_party/dawn/include/dawn/dawn_proc_table.h"
#include "third_party/dawn/include/dawn/webgpu.h"

namespace webnn {

struct WebGpuContextProperties;

}  // namespace webnn

namespace webnn::tflite {

// The internal contents of an MLTensor.
//
// Either a host allocation (the default) or a WebGPU buffer on the context's
// device when the context runs LiteRT in the renderer over the Dawn wire. A
// GPU-resident content is handed to LiteRT as a packed WebGPU tensor buffer, so
// the delegate keeps graph inputs and outputs on the GPU instead of downloading
// every output after each dispatch; readTensor is then one copy-and-map per
// read, and chained dispatches never touch the CPU. The GPU methods must run on
// the sequence that owns the Dawn wire client (the context's owning sequence);
// this is checked. `BeginRead()` is `const` although it is not thread-safe:
// GPU reads mutate the pending reads and the staging buffer cache.
class BufferContent {
 public:
  // `src` views the content's bytes (the host allocation, or the mapped
  // readback buffer of a GPU content) and is only valid until `done` is run;
  // `done` must be run exactly once, on this sequence. An empty `src` means
  // the read failed.
  using ReadyCallback = base::OnceCallback<void(base::span<const uint8_t> src,
                                                base::OnceClosure done)>;

  explicit BufferContent(size_t size);

  // Creates a GPU-resident content: a buffer with storage and copy usages on
  // `webgpu`'s device, sized up to a multiple of eight (see
  // `AlignForConverter()`). Returns null if that size exceeds the device's
  // buffer or storage binding limits, in which case the caller keeps the
  // tensor in host memory.
  static std::unique_ptr<BufferContent> CreateOnWebGpuDevice(
      size_t size,
      const WebGpuContextProperties& webgpu);

  BufferContent(const BufferContent&) = delete;
  BufferContent& operator=(const BufferContent&) = delete;

  ~BufferContent();

  bool IsGpu() const { return wgpu_buffer_ != nullptr; }

  // Host content only.
  base::span<uint8_t> AsSpan() const;

  // The host allocation size, or the WebGPU buffer size (`size()` rounded up
  // to a multiple of eight) for a GPU-resident content.
  size_t AllocatedSize() const;

  // The tensor's packed byte length.
  size_t size() const { return size_; }

  // GPU content only.
  WGPUBuffer wgpu_buffer() const { return wgpu_buffer_; }

  // Copies `src` (exactly `size()` bytes) into the content: a memcpy for a
  // host content, a queue write for a GPU content (ordered after earlier
  // queue work, nothing to wait for).
  void Write(base::span<const uint8_t> src);

  // Reads the content without an intermediate copy: synchronously for a host
  // content; for a GPU content a copy into a staging buffer, a map and a
  // flush, with `ready` run from the map callback on this sequence. The
  // caller copies out of the span and runs `done`, which unmaps. The copy is
  // submitted now, so the read observes the content as of this call even if a
  // `Write()` follows before the map completes. Each read in flight has its
  // own staging buffer, and a read in flight completes even if this content is
  // destroyed first.
  void BeginRead(ReadyCallback ready) const;

  // GPU content only. Copies the content into `dst` (exactly `size()` bytes),
  // blocking this sequence until the GPU copy and the map are done. Returns
  // false, leaving `dst` unspecified, if that failed.
  bool ReadSync(base::span<uint8_t> dst) const;

 private:
  BufferContent(size_t size,
                const WebGpuContextProperties& webgpu,
                WGPUBuffer buffer,
                WGPUQueue queue);

  // The staging buffers and reads in flight of a GPU content. Reference
  // counted because a read outlives the content it reads when the content is
  // destroyed (for example replaced by a host copy) before its map completes.
  class ReadState;

  // Host content.
  // TODO(https://crbug.com/40278771): Use a real hardware buffer on platforms
  // where that would be beneficial.
  const std::unique_ptr<void, base::AlignedFreeDeleter> buffer_;
  const size_t size_;
  const size_t allocated_size_;

  // GPU content. The proc table comes from the context's
  // WebGpuContextProperties; the copied `flush_` closure keeps the Dawn client
  // (and so the proc table) alive for as long as this content. Declared before
  // the members below so it is destroyed after them.
  base::RepeatingClosure flush_;
  raw_ptr<const DawnProcTable> procs_ = nullptr;
  raw_ptr<WGPUQueueImpl> queue_ = nullptr;
  raw_ptr<WGPUBufferImpl> wgpu_buffer_ = nullptr;
  scoped_refptr<ReadState> read_state_;
  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace webnn::tflite

#endif  // SERVICES_WEBNN_TFLITE_BUFFER_CONTENT_TFLITE_H_
