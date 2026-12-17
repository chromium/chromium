// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/webnn/tflite/buffer_content_tflite.h"

#include <algorithm>
#include <array>
#include <memory>
#include <utility>

#include "base/bits.h"
#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/ref_counted.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/time/time.h"
#include "services/webnn/public/cpp/webgpu_context_properties.h"
#include "third_party/litert/src/tflite/util.h"
#include "third_party/tflite/buildflags.h"

#if BUILDFLAG(BUILD_TFLITE_WITH_XNNPACK)
#include "third_party/xnnpack/src/include/xnnpack.h"  // nogncheck
#endif

namespace webnn::tflite {

namespace {

size_t AddPaddingIfNecessary(size_t size) {
#if BUILDFLAG(BUILD_TFLITE_WITH_XNNPACK)
  // The XNNPACK delegate may read up to XNN_EXTRA_BYTES beyond the
  // length of the buffer.
  size += XNN_EXTRA_BYTES;
#endif
  return size;
}

// The ML Drift converter that reads a packed buffer into a tensor loads whole
// slices of four elements (`ReadPerChannel`), so for 16-bit elements it reads
// eight bytes even from a tensor of one element. A buffer that is only padded
// to four bytes is then read partly out of bounds, with an implementation
// defined result. Size the buffer to a multiple of eight bytes; the padding is
// zero (WebGPU zero-initializes).
size_t AlignForConverter(size_t size) {
  return base::bits::AlignUp(size, size_t{8});
}

// How long `ReadSync()` waits for its readback before giving up. Long enough
// for the queued GPU work that the copy runs after; a readback that takes
// longer means the GPU process is hung or the GPU context is lost.
constexpr base::TimeDelta kReadSyncTimeout = base::Seconds(10);

}  // namespace

// The state shared between a GPU content and its reads in flight.
class BufferContent::ReadState : public base::RefCounted<ReadState> {
 public:
  ReadState(const WebGpuContextProperties& webgpu, size_t staging_size)
      : flush_(webgpu.webgpu_flush),
        procs_(webgpu.dawn_procs.get()),
        device_(webgpu.wgpu_device.get()),
        staging_size_(staging_size) {}

  ReadState(const ReadState&) = delete;
  ReadState& operator=(const ReadState&) = delete;

  // Copies `src` into a staging buffer, maps it, and runs `ready` from the map
  // callback, with the first `size` bytes. See `BufferContent::BeginRead()`.
  void BeginRead(WGPUBuffer src,
                 WGPUQueue queue,
                 size_t size,
                 ReadyCallback ready) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    WGPUBuffer staging_buffer = TakeStagingBuffer();
    const uint64_t read_id = next_read_id_++;
    pending_reads_.emplace(read_id,
                           PendingRead(staging_buffer, size, std::move(ready)));
    SubmitCopy(src, queue, staging_buffer);

    // Dawn runs a map callback exactly once, with `CallbackCancelled` if the
    // wire is shut down first, so `OnMapped()` always frees this.
    WGPUBufferMapCallbackInfo info = {};
    info.mode = WGPUCallbackMode_AllowProcessEvents;
    info.callback = &ReadState::OnMapped;
    info.userdata1 =
        std::make_unique<MapUserData>(base::WrapRefCounted(this), read_id)
            .release();
    procs_->bufferMapAsync(staging_buffer, WGPUMapMode_Read, 0, staging_size_,
                           info);
    flush_.Run();
  }

  bool ReadSync(WGPUBuffer src, WGPUQueue queue, base::span<uint8_t> dst) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    WGPUBuffer staging_buffer = TakeStagingBuffer();
    SubmitCopy(src, queue, staging_buffer);

    // The callback can run after this function returns if the wait fails or
    // times out, so it owns a reference to the result.
    auto result = base::MakeRefCounted<SyncMapResult>();
    result->AddRef();
    WGPUBufferMapCallbackInfo info = {};
    info.mode = WGPUCallbackMode_WaitAnyOnly;
    info.callback = &ReadState::OnSyncMapped;
    info.userdata1 = result.get();
    WGPUFuture future = procs_->bufferMapAsync(staging_buffer, WGPUMapMode_Read,
                                               0, staging_size_, info);
    flush_.Run();

    WGPUAdapter adapter = procs_->deviceGetAdapter(device_);
    WGPUInstance instance = procs_->adapterGetInstance(adapter);
    WGPUFutureWaitInfo wait_info = {};
    wait_info.future = future;
    WGPUWaitStatus wait_status;
    {
      // Waits for the GPU process: the wire client handles its replies on the
      // IO thread, so this sequence can block. The wait must be bounded: a
      // lost GPU context disconnects the wire (which cancels the map) from a
      // task posted to this sequence, so that can't happen while it waits.
      base::ScopedBlockingCall scoped_blocking_call(
          FROM_HERE, base::BlockingType::WILL_BLOCK);
      wait_status = procs_->instanceWaitAny(
          instance, 1, &wait_info,
          static_cast<uint64_t>(kReadSyncTimeout.InNanoseconds()));
    }
    procs_->instanceRelease(instance);
    procs_->adapterRelease(adapter);

    const void* mapped = nullptr;
    if (wait_status == WGPUWaitStatus_Success &&
        result->status == WGPUMapAsyncStatus_Success) {
      mapped =
          procs_->bufferGetConstMappedRange(staging_buffer, 0, staging_size_);
    }
    if (!mapped) {
      LOG(ERROR) << "[WebNN] Reading back a tensor failed"
                 << (wait_status == WGPUWaitStatus_TimedOut ? " (timed out)"
                                                            : "")
                 << ".";
      DestroyStagingBuffer(staging_buffer);
      flush_.Run();
      return false;
    }
    // SAFETY: the mapped range is `staging_size_` >= `dst.size()` bytes.
    dst.copy_from(UNSAFE_BUFFERS(
        base::span(static_cast<const uint8_t*>(mapped), dst.size())));
    procs_->bufferUnmap(staging_buffer);
    KeepStagingBuffer(staging_buffer);
    return true;
  }

 private:
  friend class base::RefCounted<ReadState>;

  // A read whose copy has been submitted and whose map is in flight or whose
  // caller has not yet run `done`.
  struct PendingRead {
    PendingRead(WGPUBuffer staging_buffer, size_t size, ReadyCallback ready)
        : staging_buffer(staging_buffer), size(size), ready(std::move(ready)) {}
    PendingRead(PendingRead&&) = default;
    PendingRead& operator=(PendingRead&&) = default;

    raw_ptr<WGPUBufferImpl> staging_buffer;
    size_t size;
    ReadyCallback ready;
  };

  // The user data of a map callback.
  struct MapUserData {
    MapUserData(scoped_refptr<ReadState> state, uint64_t read_id)
        : state(std::move(state)), read_id(read_id) {}

    scoped_refptr<ReadState> state;
    uint64_t read_id;
  };

  // The result of a blocking map. One reference is held by the callback, which
  // Dawn runs exactly once.
  struct SyncMapResult : base::RefCounted<SyncMapResult> {
    WGPUMapAsyncStatus status = WGPUMapAsyncStatus_Error;

   private:
    friend class base::RefCounted<SyncMapResult>;
    ~SyncMapResult() = default;
  };

  ~ReadState() {
    // A map in flight holds a reference, so a read can only be pending here if
    // its caller dropped `done` without running it. Its staging buffer (still
    // mapped) is destroyed with the rest.
    for (auto& [id, read] : pending_reads_) {
      DestroyStagingBuffer(read.staging_buffer.ExtractAsDangling());
    }
    if (idle_staging_buffer_) {
      DestroyStagingBuffer(idle_staging_buffer_.ExtractAsDangling());
    }
    flush_.Run();
  }

  static void OnMapped(WGPUMapAsyncStatus status,
                       WGPUStringView message,
                       void* userdata1,
                       void* userdata2) {
    std::unique_ptr<MapUserData> data(static_cast<MapUserData*>(userdata1));
    data->state->CompleteRead(data->read_id, status);
  }

  static void OnSyncMapped(WGPUMapAsyncStatus status,
                           WGPUStringView message,
                           void* userdata1,
                           void* userdata2) {
    auto* result = static_cast<SyncMapResult*>(userdata1);
    result->status = status;
    result->Release();
  }

  // Each read in flight needs its own staging buffer: the copy is submitted
  // when the read begins, ahead of any later write, so it can't share a buffer
  // with a read whose data has not been handed out yet. Reuses the buffer a
  // finished read kept. Never null: if the allocation fails the wire client
  // returns an error buffer, whose map then fails (see `FailRead()`).
  WGPUBuffer TakeStagingBuffer() {
    if (idle_staging_buffer_) {
      WGPUBuffer staging_buffer = idle_staging_buffer_;
      idle_staging_buffer_ = nullptr;
      return staging_buffer;
    }
    WGPUBufferDescriptor desc = {};
    desc.label = {"webnn-tensor-readback", WGPU_STRLEN};
    desc.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
    desc.size = staging_size_;
    desc.mappedAtCreation = false;
    return procs_->deviceCreateBuffer(device_, &desc);
  }

  // Copies after whatever the queue already holds (the dispatch that produced
  // the tensor).
  void SubmitCopy(WGPUBuffer src, WGPUQueue queue, WGPUBuffer staging_buffer) {
    WGPUCommandEncoder encoder =
        procs_->deviceCreateCommandEncoder(device_, nullptr);
    procs_->commandEncoderCopyBufferToBuffer(encoder, src, 0, staging_buffer, 0,
                                             staging_size_);
    WGPUCommandBuffer commands = procs_->commandEncoderFinish(encoder, nullptr);
    procs_->queueSubmit(queue, 1, &commands);
    procs_->commandBufferRelease(commands);
    procs_->commandEncoderRelease(encoder);
  }

  void CompleteRead(uint64_t read_id, WGPUMapAsyncStatus status) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    auto it = pending_reads_.find(read_id);
    CHECK(it != pending_reads_.end());
    WGPUBuffer staging_buffer = it->second.staging_buffer;
    if (status != WGPUMapAsyncStatus_Success) {
      LOG(ERROR) << "[WebNN] Mapping the readback buffer of a tensor failed: "
                 << static_cast<int>(status);
      FailRead(read_id);
      return;
    }
    const void* mapped =
        procs_->bufferGetConstMappedRange(staging_buffer, 0, staging_size_);
    if (!mapped) {
      FailRead(read_id);
      return;
    }
    // The range stays mapped until the caller has copied out of it and runs
    // `done` on this sequence.
    // SAFETY: the mapped range is `staging_size_` >= `size` bytes.
    base::span<const uint8_t> src = UNSAFE_BUFFERS(
        base::span(static_cast<const uint8_t*>(mapped), it->second.size));
    ReadyCallback ready = std::move(it->second.ready);
    std::move(ready).Run(
        src, base::BindOnce(&ReadState::FinishRead, base::WrapRefCounted(this),
                            read_id));
  }

  void FailRead(uint64_t read_id) {
    auto it = pending_reads_.find(read_id);
    CHECK(it != pending_reads_.end());
    ReadyCallback ready = std::move(it->second.ready);
    // The staging buffer may be an error buffer, or one whose map failed. Drop
    // it so the next read allocates a fresh one instead of failing forever.
    DestroyStagingBuffer(it->second.staging_buffer.ExtractAsDangling());
    pending_reads_.erase(it);
    flush_.Run();
    std::move(ready).Run({}, base::DoNothing());
  }

  void FinishRead(uint64_t read_id) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    auto it = pending_reads_.find(read_id);
    CHECK(it != pending_reads_.end());
    WGPUBuffer staging_buffer = it->second.staging_buffer;
    pending_reads_.erase(it);
    procs_->bufferUnmap(staging_buffer);
    KeepStagingBuffer(staging_buffer);
  }

  // Keeps an unmapped staging buffer for the next read, or destroys it if one
  // is already kept.
  void KeepStagingBuffer(WGPUBuffer staging_buffer) {
    if (idle_staging_buffer_) {
      DestroyStagingBuffer(staging_buffer);
    } else {
      idle_staging_buffer_ = staging_buffer;
    }
  }

  // Destroys and releases `staging_buffer` without flushing.
  void DestroyStagingBuffer(WGPUBuffer staging_buffer) {
    procs_->bufferDestroy(staging_buffer);
    procs_->bufferRelease(staging_buffer);
  }

  // Declared first so it's destroyed last: it keeps the Dawn client (and so
  // `procs_` and `device_`) alive.
  base::RepeatingClosure flush_;
  raw_ptr<const DawnProcTable> procs_;
  raw_ptr<WGPUDeviceImpl> device_;
  const size_t staging_size_;
  base::flat_map<uint64_t, PendingRead> pending_reads_;
  uint64_t next_read_id_ = 0;
  raw_ptr<WGPUBufferImpl> idle_staging_buffer_ = nullptr;
  SEQUENCE_CHECKER(sequence_checker_);
};

BufferContent::BufferContent(size_t size)
    : buffer_(base::AlignedCalloc(1,
                                  AddPaddingIfNecessary(size),
                                  ::tflite::kDefaultTensorAlignment)),
      size_(size),
      allocated_size_(AddPaddingIfNecessary(size)) {
  // `base::AlignedCalloc()` zeroes the entire allocated region, including the
  // XNN_EXTRA_BYTES padding, so that out-of-bounds reads by the XNNPACK
  // delegate see deterministic values.
}

BufferContent::BufferContent(size_t size,
                             const WebGpuContextProperties& webgpu,
                             WGPUBuffer buffer,
                             WGPUQueue queue)
    : buffer_(nullptr),
      size_(size),
      allocated_size_(AlignForConverter(size)),
      flush_(webgpu.webgpu_flush),
      procs_(webgpu.dawn_procs.get()),
      queue_(queue),
      wgpu_buffer_(buffer),
      read_state_(base::MakeRefCounted<ReadState>(webgpu, allocated_size_)) {}

// static
std::unique_ptr<BufferContent> BufferContent::CreateOnWebGpuDevice(
    size_t size,
    const WebGpuContextProperties& webgpu) {
  CHECK(webgpu.IsValid());
  const DawnProcTable* procs = webgpu.dawn_procs.get();
  WGPUDevice device = webgpu.wgpu_device.get();

  // The Dawn wire client never returns null for a buffer that is not mapped at
  // creation: a buffer that exceeds the device's limits is an error buffer that
  // only fails WebGPU validation later (at dispatch). Check the limits here,
  // which the client caches (no round trip), so that the caller can keep the
  // tensor in host memory instead. ML Drift binds the whole buffer as a storage
  // buffer.
  const size_t allocated_size = AlignForConverter(size);
  WGPULimits limits = {};
  if (allocated_size < size ||
      procs->deviceGetLimits(device, &limits) != WGPUStatus_Success ||
      allocated_size > limits.maxBufferSize ||
      allocated_size > limits.maxStorageBufferBindingSize) {
    return nullptr;
  }

  WGPUBufferDescriptor desc = {};
  desc.label = {"webnn-tensor", WGPU_STRLEN};
  desc.usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc |
               WGPUBufferUsage_CopyDst;
  desc.size = allocated_size;
  desc.mappedAtCreation = false;
  // A buffer within the limits can still fail to allocate (out of memory).
  // The wire client then returns an error buffer, and the error only reaches
  // the device's uncaptured error callback, so the tensor is created anyway:
  // later writes and dispatches fail validation, and reads return zero or
  // stale bytes instead of an error.
  // Detecting this needs an error scope around the creation, whose result
  // arrives asynchronously, and a failed state for the content.
  // TODO(crbug.com/594841965): Report a failed allocation to the caller.
  WGPUBuffer buffer = procs->deviceCreateBuffer(device, &desc);
  // The device's singleton queue; released in the destructor.
  WGPUQueue queue = procs->deviceGetQueue(device);
  return base::WrapUnique(new BufferContent(size, webgpu, buffer, queue));
}

BufferContent::~BufferContent() {
  if (!IsGpu()) {
    return;
  }
  // Reads in flight keep `read_state_` (and their staging buffers) alive and
  // complete as usual. Releasing a buffer only serializes a command into the
  // wire, and the GPU process keeps the memory until it is flushed. Destroy
  // the buffer explicitly and flush so it is reclaimed now rather than at the
  // next unrelated flush.
  procs_->bufferDestroy(wgpu_buffer_);
  procs_->bufferRelease(wgpu_buffer_.ExtractAsDangling());
  procs_->queueRelease(queue_.ExtractAsDangling());
  flush_.Run();
}

base::span<uint8_t> BufferContent::AsSpan() const {
  CHECK(!IsGpu());
  // SAFETY: `base::AlignedCalloc()` allocated at least `size_` zeroed bytes.
  return UNSAFE_BUFFERS(
      base::span(reinterpret_cast<uint8_t*>(buffer_.get()), size_));
}

size_t BufferContent::AllocatedSize() const {
  return allocated_size_;
}

void BufferContent::Write(base::span<const uint8_t> src) {
  CHECK_EQ(src.size(), size_);
  if (!IsGpu()) {
    AsSpan().copy_from(src);
    return;
  }
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Queue writes need a size that is a multiple of four: write the aligned
  // prefix straight from `src`, then the last one to three bytes in a padded
  // word.
  const size_t aligned_size = src.size() - (src.size() % 4);
  if (aligned_size > 0) {
    procs_->queueWriteBuffer(queue_, wgpu_buffer_, 0, src.data(), aligned_size);
  }
  if (aligned_size < src.size()) {
    std::array<uint8_t, 4> tail = {};
    base::span(tail).copy_prefix_from(src.subspan(aligned_size));
    procs_->queueWriteBuffer(queue_, wgpu_buffer_, aligned_size, tail.data(),
                             tail.size());
  }
}

void BufferContent::BeginRead(ReadyCallback ready) const {
  if (!IsGpu()) {
    std::move(ready).Run(AsSpan(), base::DoNothing());
    return;
  }
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  read_state_->BeginRead(wgpu_buffer_, queue_, size_, std::move(ready));
}

bool BufferContent::ReadSync(base::span<uint8_t> dst) const {
  CHECK(IsGpu());
  CHECK_EQ(dst.size(), size_);
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return read_state_->ReadSync(wgpu_buffer_, queue_, dst);
}

}  // namespace webnn::tflite
