// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/webnn/tflite/tensor_impl_tflite.h"

#include <climits>
#include <memory>
#include <utility>

#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/containers/heap_array.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/notimplemented.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "services/webnn/public/cpp/in_renderer_tensor_handle.h"
#include "services/webnn/public/cpp/webgpu_context_properties.h"
#include "services/webnn/public/cpp/webnn_trace.h"
#include "services/webnn/public/mojom/webnn_tensor.mojom.h"
#include "services/webnn/tflite/buffer_content_tflite.h"
#include "services/webnn/webnn_context_impl.h"
#include "services/webnn/webnn_utils.h"
#include "third_party/litert/src/tflite/util.h"

namespace webnn::tflite {

namespace {

// Fast-path handle registered on the in-renderer path. Blink invokes
// `WriteTensor`/`BeginReadTensor` directly from the renderer main thread, and
// each posts a task to `owning_task_runner_` so all tensor I/O and graph
// dispatches execute synchronously in FIFO order on the context's sequence.
// `WriteTensor` snapshots the payload once on the caller's sequence into a host
// `BufferContent`. On the owning sequence a host tensor swaps that snapshot in
// (no second copy), whereas a GPU-resident tensor uploads it with a queue write
// (see BufferContent) because its WebGPU buffer must stay the same object.
// Which one applies is decided at that point since a tensor's kind can change
// (a GPU tensor bound to a CPU-shared graph I/O is moved to host memory).
// `BeginReadTensor` copies the content's bytes (the host allocation, or the
// mapped readback buffer) on the owning sequence and hands the copy to the
// caller's sequence, so later operations cannot change the bytes being read.
class TfliteInRendererTensorHandle final : public InRendererTensorHandle {
 public:
  TfliteInRendererTensorHandle(
      base::WeakPtr<TensorImplTflite> tensor,
      base::WeakPtr<WebNNContextImpl> context,
      const blink::WebNNTensorToken& tensor_token,
      scoped_refptr<base::SequencedTaskRunner> owning_task_runner)
      : InRendererTensorHandle(std::move(owning_task_runner)),
        tensor_(std::move(tensor)),
        context_(std::move(context)),
        tensor_token_(tensor_token) {}

  TfliteInRendererTensorHandle(const TfliteInRendererTensorHandle&) = delete;
  TfliteInRendererTensorHandle& operator=(const TfliteInRendererTensorHandle&) =
      delete;

  void WriteTensor(base::span<const uint8_t> src) override {
    // Snapshot on the caller's sequence (V8 ArrayBuffer storage cannot be
    // accessed from the owning sequence). A host allocation needs no Dawn
    // client, so it is safe to create here; `WriteOnOwningSequence` swaps it
    // into a host tensor instead of copying it again.
    auto snapshot = std::make_unique<BufferContent>(src.size());
    snapshot->AsSpan().copy_from(src);
    owning_task_runner()->PostTask(
        FROM_HERE,
        base::BindOnce(&TfliteInRendererTensorHandle::WriteOnOwningSequence,
                       this, std::move(snapshot)));
  }

  void BeginReadTensor(ReadCallback ready_to_copy) override {
    // Bind the reply back to the caller's sequence.
    ReadCallback bound_ready_to_copy =
        base::BindPostTaskToCurrentDefault(std::move(ready_to_copy), FROM_HERE);
    owning_task_runner()->PostTask(
        FROM_HERE,
        base::BindOnce(&TfliteInRendererTensorHandle::ReadOnOwningSequence,
                       this, std::move(bound_ready_to_copy)));
  }

  void Destroy() override {
    owning_task_runner()->PostTask(
        FROM_HERE,
        base::BindOnce(&TfliteInRendererTensorHandle::DestroyOnOwningSequence,
                       this));
  }

 private:
  ~TfliteInRendererTensorHandle() override = default;

  void WriteOnOwningSequence(std::unique_ptr<BufferContent> snapshot) {
    ScopedTrace scoped_trace("TfliteInRendererTensorHandle::Write");
    if (!tensor_) {
      return;
    }
    scoped_trace.AddStep("Begin write");
    if (tensor_->GetBufferContent().IsGpu()) {
      tensor_->GetBufferContent().Write(snapshot->AsSpan());
    } else {
      tensor_->SetBufferContent(std::move(snapshot));
    }
    scoped_trace.AddStep("End write");
  }

  void ReadOnOwningSequence(ReadCallback ready_to_copy) {
    ScopedTrace scoped_trace("TfliteInRendererTensorHandle::Read");
    if (!tensor_) {
      std::move(ready_to_copy)
          .Run(base::span<const uint8_t>(), base::DoNothing());
      return;
    }
    scoped_trace.AddStep("Begin read");
    // Host tensor: the callback below runs now with the allocation. GPU
    // tensor: from the map callback with the mapped readback buffer. Copy the
    // bytes on this (owning) sequence before handing them to the caller. The
    // caller copies from another sequence, and a write, a dispatch or the
    // destruction of the tensor queued behind this read would otherwise
    // modify or free the memory it is reading.
    tensor_->GetBufferContent().BeginRead(base::BindOnce(
        [](ReadCallback ready_to_copy, ScopedTrace scoped_trace,
           base::span<const uint8_t> src, base::OnceClosure done) {
          // An empty `src` means the read failed.
          // TODO(crbug.com/594839312): Let `ReadCallback` report a failed read,
          // so that Blink rejects with UnknownError as on the mojo path
          // instead of reporting the tensor as destroyed.
          auto copy = base::HeapArray<uint8_t>::CopiedFrom(src);
          std::move(done).Run();
          base::span<const uint8_t> copied = copy.as_span();
          base::OnceClosure read_complete = base::BindOnce(
              [](base::HeapArray<uint8_t> /*keep_alive*/,
                 ScopedTrace scoped_trace) {
                scoped_trace.AddStep("End read");
              },
              std::move(copy), std::move(scoped_trace));
          std::move(ready_to_copy).Run(copied, std::move(read_complete));
        },
        std::move(ready_to_copy), std::move(scoped_trace)));
  }

  void DestroyOnOwningSequence() {
    if (context_) {
      context_->DestroyTensorFromInRenderer(tensor_token_);
    }
  }

  const base::WeakPtr<TensorImplTflite> tensor_;
  const base::WeakPtr<WebNNContextImpl> context_;
  const blink::WebNNTensorToken tensor_token_;
};

}  // namespace

// static
base::expected<scoped_refptr<WebNNTensorImpl>, mojom::ErrorPtr>
TensorImplTflite::Create(
    mojo::PendingAssociatedReceiver<mojom::WebNNTensor> receiver,
    WebNNContextImpl& context,
    mojom::TensorInfoPtr tensor_info,
    const WebGpuContextProperties* webgpu_properties) {
  size_t size = tensor_info->descriptor.PackedByteLength();
  // Invalid values are rejected in GraphBuilder.
  CHECK(base::IsValueInRangeForNumericType<int>(size));

  std::unique_ptr<BufferContent> buffer_content;
  if (webgpu_properties) {
    buffer_content =
        BufferContent::CreateOnWebGpuDevice(size, *webgpu_properties);
    // A tensor too large for a WebGPU buffer on the device stays in host
    // memory, as it was before tensors could be GPU-resident;
    // `GraphImplLiteRt` binds host and GPU tensors alike.
    if (!buffer_content) {
      VLOG(1) << "[WebNN] A tensor of " << size
              << " bytes exceeds the WebGPU buffer limits and is kept in host "
                 "memory.";
    }
  }
  if (!buffer_content) {
    buffer_content = std::make_unique<BufferContent>(size);
  }
  auto tensor = base::MakeRefCounted<TensorImplTflite>(
      std::move(receiver), context, std::move(tensor_info),
      std::move(buffer_content), base::PassKey<TensorImplTflite>());

  // On the in-renderer path, register a fast-path handle so Blink can bypass
  // the mojo `WebNNTensor` interface for writeTensor/readTensor. Registration
  // happens synchronously before `WebNNContextImpl::CreateTensor` posts the
  // `CreateTensor` reply, so Blink is guaranteed to observe the entry when
  // the reply is delivered.
  if (tensor->IsInRenderer()) {
    InRendererTensorRegistry::Register(
        tensor->handle(),
        base::MakeRefCounted<TfliteInRendererTensorHandle>(
            tensor->AsWeakPtr(), context.AsWeakPtr(), tensor->handle(),
            base::WrapRefCounted(context.owning_task_runner())));
  }
  return tensor;
}

TensorImplTflite::TensorImplTflite(
    mojo::PendingAssociatedReceiver<mojom::WebNNTensor> receiver,
    WebNNContextImpl& context,
    mojom::TensorInfoPtr tensor_info,
    std::unique_ptr<BufferContent> buffer_content,
    base::PassKey<TensorImplTflite>)
    : WebNNTensorImpl(std::move(receiver), context, std::move(tensor_info)),
      buffer_content_(std::move(buffer_content)) {}

TensorImplTflite::~TensorImplTflite() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsInRenderer()) {
    InRendererTensorRegistry::Unregister(handle());
  }
}

const BufferContent& TensorImplTflite::GetBufferContent() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return *buffer_content_;
}

BufferContent& TensorImplTflite::GetBufferContent() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return *buffer_content_;
}

void TensorImplTflite::SetBufferContent(
    std::unique_ptr<BufferContent> buffer_content) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(buffer_content->AsSpan().size(), PackedByteLength());
  buffer_content_ = std::move(buffer_content);
}

bool TensorImplTflite::MoveToHostMemory() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!buffer_content_->IsGpu()) {
    return true;
  }
  // Block until the GPU copy of the bytes is done. Reads of the GPU content
  // that are still in flight complete on their own after it is replaced.
  auto host = std::make_unique<BufferContent>(buffer_content_->size());
  if (!buffer_content_->ReadSync(host->AsSpan())) {
    // Don't replace the tensor with made-up data.
    LOG(ERROR) << "[WebNN] Failed to read back a GPU-resident tensor.";
    return false;
  }
  SetBufferContent(std::move(host));
  return true;
}

void TensorImplTflite::ReplaceWithHostMemory() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!buffer_content_->IsGpu()) {
    return;
  }
  // No readback: the bytes are about to be overwritten. Reads of the GPU
  // content that are still in flight complete on their own after it is
  // replaced.
  SetBufferContent(std::make_unique<BufferContent>(buffer_content_->size()));
}

void TensorImplTflite::ReadTensorImpl(ReadTensorCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  ScopedTrace scoped_trace("TensorImplTflite::ReadTensorImpl");
  scoped_trace.AddStep("Begin read");
  if (!buffer_content_->IsGpu()) {
    // Host tensor: the bytes are available now.
    std::move(callback).Run(mojom::ReadTensorResult::NewBuffer(
        context_->WriteDataToDataPipeOrBigBuffer(buffer_content_->AsSpan())));
    scoped_trace.AddStep("End read");
    return;
  }
  // GPU tensor: the bytes arrive from the map callback, which writes straight
  // from the mapped range.
  buffer_content_->BeginRead(base::BindOnce(
      [](base::WeakPtr<WebNNContextImpl> context, ReadTensorCallback callback,
         ScopedTrace scoped_trace, size_t expected_size,
         base::span<const uint8_t> src, base::OnceClosure done) {
        if (context) {
          // An empty or short range means the readback failed.
          if (src.size() != expected_size) {
            std::move(callback).Run(mojom::ReadTensorResult::NewError(
                mojom::Error::New(mojom::Error::Code::kUnknownError,
                                  "Failed to read the WebGPU buffer backing "
                                  "the tensor.")));
          } else {
            std::move(callback).Run(mojom::ReadTensorResult::NewBuffer(
                context->WriteDataToDataPipeOrBigBuffer(src)));
          }
        }
        std::move(done).Run();
        scoped_trace.AddStep("End read");
      },
      context_->AsWeakPtr(), std::move(callback), std::move(scoped_trace),
      buffer_content_->size()));
}

void TensorImplTflite::WriteTensorImpl(mojo_base::BigBuffer src_buffer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  ScopedTrace scoped_trace("TensorImplTflite::WriteTensorImpl");
  scoped_trace.AddStep("Begin write");
  if (buffer_content_->IsGpu()) {
    if (src_buffer.size() != 0) {
      // The BigBuffer is addressable host memory: one queue write straight from
      // it (the write copies before returning).
      buffer_content_->Write(base::span(src_buffer));
    } else {
      // Data pipe: drain into a host buffer, then one queue write. If the pipe
      // read fails the context is lost and `staged` is left uninitialized, so
      // don't upload it.
      auto staged = base::HeapArray<uint8_t>::Uninit(buffer_content_->size());
      if (context_->ReadDataFromBigBufferOrDataPipe(std::move(src_buffer),
                                                    staged)) {
        buffer_content_->Write(staged);
      }
    }
  } else {
    context_->ReadDataFromBigBufferOrDataPipe(std::move(src_buffer),
                                              buffer_content_->AsSpan());
  }
  scoped_trace.AddStep("End write");
}

bool TensorImplTflite::ImportTensorImpl(ScopedAccessPtr access) {
  NOTIMPLEMENTED();
  return false;
}

void TensorImplTflite::ExportTensorImpl(ScopedAccessPtr access) {
  NOTIMPLEMENTED();
}

}  // namespace webnn::tflite
