// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ml/webnn/ml_tensor.h"

#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/rand_util.h"
#include "base/task/bind_post_task.h"
#include "base/trace_event/trace_event.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "gpu/command_buffer/client/client_shared_image.h"
#include "gpu/config/gpu_finch_features.h"
#include "services/webnn/public/cpp/in_renderer_tensor_handle.h"
#include "services/webnn/public/cpp/ml_tensor_usage.h"
#include "services/webnn/public/cpp/operand_descriptor.h"
#include "services/webnn/public/mojom/webnn_tensor.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_arraybufferallowshared_arraybufferviewallowshared.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_ml_tensor_descriptor.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_array_buffer_util.h"
#include "third_party/blink/renderer/modules/ml/ml_context.h"
#include "third_party/blink/renderer/modules/ml/webnn/ml_error.h"
#include "third_party/blink/renderer/modules/ml/webnn/ml_graph_utils.h"
#include "third_party/blink/renderer/modules/webgpu/gpu_buffer.h"
#include "third_party/blink/renderer/modules/webgpu/gpu_device.h"
#include "third_party/blink/renderer/platform/graphics/gpu/webgpu_mailbox_buffer.h"
#include "third_party/blink/renderer/platform/heap/cross_thread_handle.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"

namespace blink {

namespace {

const char kTensorDestroyedError[] =
    "Tensor has been destroyed or context is lost.";

const char kTensorExportedError[] = "Tensor has been exported to WebGPU.";

const char kTensorWebGPUInteropUnsupportedError[] =
    "The tensor does not support WebGPU interop.";

void RecordReadTensorTime(base::ElapsedTimer read_tensor_timer) {
  base::UmaHistogramMediumTimes("WebNN.MLTensor.TimingMs.Read",
                                read_tensor_timer.Elapsed());
}

bool IsFallbackToTensorExportSyncRequired() {
#if BUILDFLAG(IS_MAC)
  return true;
#else
  return !features::IsSyncPointGraphValidationEnabled();
#endif
}

}  // namespace

MLTensor::MLTensor(
    ExecutionContext* execution_context,
    MLContext* context,
    webnn::OperandDescriptor descriptor,
    webnn::MLTensorUsage usage,
    scoped_refptr<gpu::ClientSharedImage> shared_image,
    std::unique_ptr<gpu::WebNNScopedAccess> webnn_scoped_access,
    GPUDevice* gpu_device,
    webnn::mojom::blink::CreateTensorSuccessPtr create_tensor_success,
    base::PassKey<MLContext> /*pass_key*/)
    : ml_context_(context),
      descriptor_(std::move(descriptor)),
      usage_(usage),
      webnn_handle_(std::move(create_tensor_success->tensor_handle)),
      remote_tensor_(execution_context),
      shared_image_(std::move(shared_image)),
      webnn_scoped_access_(std::move(webnn_scoped_access)),
      gpu_device_(gpu_device),
      fallback_to_sync_method_for_export_(
          IsFallbackToTensorExportSyncRequired()) {
  remote_tensor_.Bind(
      std::move(create_tensor_success->tensor_remote),
      execution_context->GetTaskRunner(TaskType::kMachineLearning));
  remote_tensor_.set_disconnect_handler(
      BindOnce(&MLTensor::OnConnectionError, WrapWeakPersistent(this)));

  // Non-null when the tensor's backend runs in this renderer process, letting
  // writeTensor/readTensor bypass Mojo (see InRendererTensorHandle).
  in_renderer_handle_ = webnn::InRendererTensorRegistry::Get(webnn_handle_);
}

MLTensor::~MLTensor() = default;

void MLTensor::Dispose() {
  if (in_renderer_handle_) {
    in_renderer_handle_->Destroy();
    in_renderer_handle_.reset();
  }
}

void MLTensor::Trace(Visitor* visitor) const {
  visitor->Trace(ml_context_);
  visitor->Trace(remote_tensor_);
  visitor->Trace(pending_reads_);
  visitor->Trace(pending_byob_resolvers_);
  visitor->Trace(gpu_buffer_);
  visitor->Trace(gpu_device_);
  ScriptWrappable::Trace(visitor);
}

V8MLOperandDataType MLTensor::dataType() const {
  return ToBlinkDataType(descriptor_.data_type());
}

Vector<uint32_t> MLTensor::shape() const {
  return Vector<uint32_t>(descriptor_.shape());
}

GPUDevice* MLTensor::gpuDevice() const {
  return gpu_device_;
}

bool MLTensor::readable() const {
  return usage_.Has(webnn::MLTensorUsageFlags::kRead);
}

bool MLTensor::writable() const {
  return usage_.Has(webnn::MLTensorUsageFlags::kWrite);
}

bool MLTensor::constant() const {
  // TODO(crbug.com/516844144): No backend currently supports constant tensors.
  return false;
}

void MLTensor::destroy() {
  // Calling OnConnectionError() will disconnect and destroy the tensor in
  // the service. The remote tensor must remain unbound after calling
  // OnConnectionError() because it is valid to call destroy() multiple times.
  OnConnectionError();
}

const webnn::OperandDescriptor& MLTensor::Descriptor() const {
  return descriptor_;
}

webnn::OperandDataType MLTensor::DataType() const {
  return descriptor_.data_type();
}

const std::vector<uint32_t>& MLTensor::Shape() const {
  return descriptor_.shape();
}

const webnn::MLTensorUsage& MLTensor::Usage() const {
  return usage_;
}

uint64_t MLTensor::PackedByteLength() const {
  return descriptor_.PackedByteLength();
}

ScriptPromise<DOMArrayBuffer> MLTensor::ReadTensorImpl(
    webnn::ScopedTrace scoped_trace,
    ScriptState* script_state,
    ExceptionState& exception_state) {
  // Remote context gets automatically unbound when the execution context
  // destructs.
  if (!remote_tensor_.is_bound()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      kTensorDestroyedError);
    return EmptyPromise();
  }

  if (gpu_buffer_) {
    exception_state.ThrowTypeError(kTensorExportedError);
    return EmptyPromise();
  }

  auto* resolver = MakeGarbageCollected<ScriptPromiseResolver<DOMArrayBuffer>>(
      script_state, exception_state.GetContext());

  const perfetto::Track track = scoped_trace.track();
  base::ElapsedTimer read_tensor_timer;
  if (in_renderer_handle_) {
    in_renderer_handle_->BeginReadTensor(base::BindPostTask(
        ml_context_->task_runner(),
        ConvertToBaseOnceCallback(CrossThreadBindOnce(
            &MLTensor::OnReadyToReadTensorFast,
            MakeUnwrappingCrossThreadHandle(this), std::move(scoped_trace),
            MakeUnwrappingCrossThreadHandle(resolver),
            std::move(read_tensor_timer)))));
  } else {
    scoped_trace.AddStep("post mojo message: ReadTensor");
    remote_tensor_->ReadTensor(
        blink::BindOnce(&MLTensor::OnDidReadTensor, WrapPersistent(this),
                        std::move(scoped_trace), WrapPersistent(resolver),
                        std::move(read_tensor_timer)));
  }

  // Allocate the result after the read is requested so the allocation
  // overlaps with backend work instead of delaying the promise resolution
  // once the data arrives.
  TRACE_EVENT("webnn", "allocate result buffer", track);
  pending_reads_.insert(
      resolver,
      ArrayBufferContents(
          descriptor_.PackedByteLength(), 1, ArrayBufferContents::kNotShared,
          ArrayBufferContents::kDontInitialize,
          ArrayBufferContents::AllocationFailureBehavior::kCrash));

  return resolver->Promise();
}

ScriptPromise<IDLUndefined> MLTensor::ReadTensorImpl(
    webnn::ScopedTrace scoped_trace,
    ScriptState* script_state,
    V8AllowSharedBufferSource* dst_data,
    ExceptionState& exception_state) {
  // Remote context gets automatically unbound when the execution context
  // destructs.
  if (!remote_tensor_.is_bound()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      kTensorDestroyedError);
    return EmptyPromise();
  }

  base::span<uint8_t> bytes = AsSpan<SharedBufferPolicy::kAllow>(*dst_data);
  if (bytes.size() < PackedByteLength()) {
    exception_state.ThrowTypeError("The destination tensor is too small.");
    return EmptyPromise();
  }

  if (gpu_buffer_) {
    exception_state.ThrowTypeError(kTensorExportedError);
    return EmptyPromise();
  }

  auto* resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
      script_state, exception_state.GetContext());
  pending_byob_resolvers_.insert(resolver);

  base::ElapsedTimer read_tensor_timer;
  if (in_renderer_handle_) {
    in_renderer_handle_->BeginReadTensor(base::BindPostTask(
        ml_context_->task_runner(),
        ConvertToBaseOnceCallback(CrossThreadBindOnce(
            &MLTensor::OnReadyToReadTensorByobFast,
            MakeUnwrappingCrossThreadHandle(this), std::move(scoped_trace),
            MakeUnwrappingCrossThreadHandle(resolver),
            MakeUnwrappingCrossThreadHandle(dst_data),
            std::move(read_tensor_timer)))));
  } else {
    remote_tensor_->ReadTensor(blink::BindOnce(
        &MLTensor::OnDidReadTensorByob, WrapPersistent(this),
        std::move(scoped_trace), WrapPersistent(resolver),
        WrapPersistent(dst_data), std::move(read_tensor_timer)));
  }

  return resolver->Promise();
}

ArrayBufferContents MLTensor::TakeReadResultBuffer(
    ScriptPromiseResolver<DOMArrayBuffer>* resolver) {
  auto it = pending_reads_.find(resolver);
  CHECK_NE(it, pending_reads_.end());
  ArrayBufferContents contents = std::move(it->value);
  pending_reads_.erase(it);
  return contents;
}

void MLTensor::OnDidReadTensor(
    webnn::ScopedTrace scoped_trace,
    ScriptPromiseResolver<DOMArrayBuffer>* resolver,
    base::ElapsedTimer read_tensor_timer,
    webnn::mojom::blink::ReadTensorResultPtr result) {
  ArrayBufferContents contents = TakeReadResultBuffer(resolver);

  if (result->is_error()) {
    const webnn::mojom::blink::Error& read_tensor_error = *result->get_error();
    resolver->RejectWithDOMException(
        WebNNErrorCodeToDOMExceptionCode(read_tensor_error.code),
        read_tensor_error.message);
    return;
  }

  if (result->get_buffer().size() == 0) {
    if (!ml_context_->read_tensor_consumer()) {
      resolver->RejectWithDOMException(
          DOMExceptionCode::kInvalidStateError,
          "ReadTensor(): No data pipe to read tensor data.");
      return;
    }
    size_t bytes_read = 0;
    if (ml_context_->read_tensor_consumer()->ReadData(
            MOJO_READ_DATA_FLAG_ALL_OR_NONE, contents.ByteSpan(), bytes_read) !=
        MOJO_RESULT_OK) {
      resolver->RejectWithDOMException(
          DOMExceptionCode::kDataError,
          "ReadTensor(): Failed to read tensor data from the data pipe.");
      return;
    }
    CHECK_EQ(bytes_read, descriptor_.PackedByteLength());
    resolver->Resolve(DOMArrayBuffer::Create(std::move(contents)));
  } else {
    CHECK_EQ(result->get_buffer().size(), descriptor_.PackedByteLength());

    contents.ByteSpan().copy_from(result->get_buffer());
    resolver->Resolve(DOMArrayBuffer::Create(std::move(contents)));
  }

  RecordReadTensorTime(std::move(read_tensor_timer));
}

void MLTensor::OnDidReadTensorByob(
    webnn::ScopedTrace scoped_trace,
    ScriptPromiseResolver<IDLUndefined>* resolver,
    V8AllowSharedBufferSource* dst_data,
    base::ElapsedTimer read_tensor_timer,
    webnn::mojom::blink::ReadTensorResultPtr result) {
  pending_byob_resolvers_.erase(resolver);

  if (result->is_error()) {
    const webnn::mojom::blink::Error& read_tensor_error = *result->get_error();
    resolver->RejectWithDOMException(
        WebNNErrorCodeToDOMExceptionCode(read_tensor_error.code),
        read_tensor_error.message);
    return;
  }

  base::span<uint8_t> bytes = AsSpan<SharedBufferPolicy::kAllow>(*dst_data);
  if (bytes.size() == 0) {
    if (result->get_buffer().size() == 0 &&
        ml_context_->read_tensor_consumer()) {
      size_t bytes_discarded = 0;
      ml_context_->read_tensor_consumer()->DiscardData(
          descriptor_.PackedByteLength(), bytes_discarded);
    }
    resolver->RejectWithTypeError("Buffer was detached.");
    return;
  }

  if (result->get_buffer().size() == 0) {
    if (!ml_context_->read_tensor_consumer()) {
      resolver->RejectWithDOMException(
          DOMExceptionCode::kInvalidStateError,
          "ReadTensor(): No data pipe to read tensor data.");
      return;
    }
    size_t bytes_read = 0;
    if (ml_context_->read_tensor_consumer()->ReadData(
            MOJO_READ_DATA_FLAG_ALL_OR_NONE,
            bytes.first(descriptor_.PackedByteLength()),
            bytes_read) != MOJO_RESULT_OK) {
      resolver->RejectWithDOMException(
          DOMExceptionCode::kDataError,
          "ReadTensor(): Failed to read tensor data from the data pipe.");
      return;
    }
    CHECK_EQ(bytes_read, descriptor_.PackedByteLength());
  } else {
    CHECK_EQ(result->get_buffer().size(), descriptor_.PackedByteLength());

    // It is safe to write into `dst_data` even though it was not transferred
    // because this method is called in a task which runs on same thread where
    // script executes, so script can't observe a partially written state
    // (unless `dst_data` is a SharedArrayBuffer).
    bytes.copy_prefix_from(result->get_buffer());
  }

  resolver->Resolve();

  RecordReadTensorTime(std::move(read_tensor_timer));
}

void MLTensor::OnReadyToReadTensorFast(
    webnn::ScopedTrace scoped_trace,
    ScriptPromiseResolver<DOMArrayBuffer>* resolver,
    base::ElapsedTimer read_tensor_timer,
    base::span<const uint8_t> src,
    base::OnceClosure read_complete) {
  CHECK(ml_context_->task_runner()->RunsTasksInCurrentSequence());

  // Releases the tensor's read lock on every exit path.
  base::ScopedClosureRunner read_complete_runner(std::move(read_complete));

  // Unlike the mojo path, the fast path still delivers the read after
  // destroy(), which clears `in_renderer_handle_`.
  if (!in_renderer_handle_) {
    return;
  }
  ArrayBufferContents contents = TakeReadResultBuffer(resolver);

  ExecutionContext* execution_context = resolver->GetExecutionContext();
  if (!IsInParallelAlgorithmRunnable(execution_context,
                                     resolver->GetScriptState())) {
    return;
  }
  CHECK(!execution_context->IsContextFrozenOrPaused());

  if (src.size() != descriptor_.PackedByteLength()) {
    resolver->RejectWithDOMException(DOMExceptionCode::kInvalidStateError,
                                     kTensorDestroyedError);
    return;
  }

  // `src` is only valid until `read_complete` is run, so copy before
  // releasing the tensor's lock.
  contents.ByteSpan().copy_from(src);
  read_complete_runner.RunAndReset();

  resolver->Resolve(DOMArrayBuffer::Create(std::move(contents)));

  RecordReadTensorTime(std::move(read_tensor_timer));
}

void MLTensor::OnReadyToReadTensorByobFast(
    webnn::ScopedTrace scoped_trace,
    ScriptPromiseResolver<IDLUndefined>* resolver,
    V8AllowSharedBufferSource* dst_data,
    base::ElapsedTimer read_tensor_timer,
    base::span<const uint8_t> src,
    base::OnceClosure read_complete) {
  CHECK(ml_context_->task_runner()->RunsTasksInCurrentSequence());

  // Releases the tensor's read lock on every exit path.
  base::ScopedClosureRunner read_complete_runner(std::move(read_complete));

  // See OnReadyToReadTensorFast().
  if (!in_renderer_handle_) {
    return;
  }
  pending_byob_resolvers_.erase(resolver);

  ExecutionContext* execution_context = resolver->GetExecutionContext();
  if (!IsInParallelAlgorithmRunnable(execution_context,
                                     resolver->GetScriptState())) {
    return;
  }
  CHECK(!execution_context->IsContextFrozenOrPaused());

  if (src.size() != descriptor_.PackedByteLength()) {
    resolver->RejectWithDOMException(DOMExceptionCode::kInvalidStateError,
                                     kTensorDestroyedError);
    return;
  }

  base::span<uint8_t> dst = AsSpan<SharedBufferPolicy::kAllow>(*dst_data);
  if (dst.size() == 0) {
    resolver->RejectWithTypeError("Buffer was detached.");
    return;
  }

  // Copy directly from the backend's buffer into `dst_data`. Writing into
  // `dst_data` even though it wasn't transferred is safe because this runs
  // in a task on the same thread where script executes, so script can't
  // observe a partially written state (unless `dst_data` is a
  // SharedArrayBuffer). `src` is only valid until `read_complete` is run,
  // so copy before releasing the tensor's lock.
  dst.copy_prefix_from(src);
  read_complete_runner.RunAndReset();

  resolver->Resolve();

  RecordReadTensorTime(std::move(read_tensor_timer));
}

void MLTensor::WriteTensorImpl(base::span<const uint8_t> src_data,
                               ExceptionState& exception_state) {
  // Remote context gets automatically unbound when the execution context
  // destructs.
  if (!remote_tensor_.is_bound()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      kTensorDestroyedError);
    return;
  }

  if (gpu_buffer_) {
    exception_state.ThrowTypeError(kTensorExportedError);
    return;
  }

  // Return early since empty written data can be ignored with no observable
  // effect.
  if (src_data.size() == 0) {
    return;
  }

  // In-renderer fast path: bypass Mojo, relying on FIFO ordering with
  // `Dispatch()` on the same backend task runner.
  if (in_renderer_handle_) {
    in_renderer_handle_->WriteTensor(src_data);
    return;
  }

  // Copy src data.
  if (ml_context_->write_tensor_producer() &&
      src_data.size() > mojo_base::BigBuffer::kMaxInlineBytes &&
      ml_context_->write_tensor_producer()->WriteAllData(src_data) ==
          MOJO_RESULT_OK) {
    remote_tensor_->WriteTensor({});
  } else {
    remote_tensor_->WriteTensor(src_data);
  }
}

void MLTensor::OnConnectionError() {
  Dispose();
  remote_tensor_.reset();
  webnn_scoped_access_.reset();

  // Rejecting a promise can run script synchronously (e.g. a debugger pause on
  // an unhandled rejection), which may re-enter destroy(). Move all pending
  // resolvers out of the members before rejecting any of them so a re-entrant
  // call finds the members empty and cannot free a backing store that is still
  // being iterated.
  HeapHashMap<Member<ScriptPromiseResolver<DOMArrayBuffer>>,
              ArrayBufferContents>
      reads;
  reads.swap(pending_reads_);
  HeapHashSet<Member<ScriptPromiseResolver<IDLUndefined>>> byob_resolvers;
  byob_resolvers.swap(pending_byob_resolvers_);

  for (const auto& resolver : reads.Keys()) {
    resolver->RejectWithDOMException(DOMExceptionCode::kInvalidStateError,
                                     kTensorDestroyedError);
  }
  // Free the preallocated buffers now rather than at the next GC.
  reads.clear();
  for (const auto& resolver : byob_resolvers) {
    resolver->RejectWithDOMException(DOMExceptionCode::kInvalidStateError,
                                     kTensorDestroyedError);
  }
}

// MLTensor::ExportToGPUImpl creates a GPUBuffer on top of the shared
// image. We use 3 different IPC interfaces to talk to the GPU service, hence
// we need to rely on sync tokens for synchronizing different GPU contexts. The
// high level approach is: before using the buffer on a given interface, wait
// on a sync token that was generated by a context on which the buffer
// originated from.
//
// Key:
// - SII - SharedImageInterface
// - WebGPU - WebGPUInterface
// - WebNN - WebNNContext
// - s1 - SI created by SharedImage service.
// - t1 - SyncToken created for SharedImage service.
// - t2 - SyncToken created for WebNN service.
// - t3 - SyncToken created for WebGPU service.
//
// clang-format off
//
//           SII                      WebGPU                    WebNN
//       s1=CreateSI()                   │                        │
//       t1=GenSyncToken()               |                        |
//            |                          |                 WaitSyncToken(t1)
//            |                          |                 CreateTensor(s1)
//            |                          │                 t2=GenSyncToken()
//            │                   WaitSyncToken(t2)               │
//            │                   Associate(s1)                   │
//            │                          |                        │
//
// Once WebGPU destroyed the buffer, WebNN resumes use of the tensor since the
// SharedImage only exists to access the tensor from WebGPU.
//
//            |                    Dissociate(s1)                 |
//            |                    t3=GenSyncToken()              |
//            |                          |                        |
//        DestroySI(s1)                  |                        │
//            │                          |                  WaitSyncToken(t3)
//            |                          |                        |
//
// clang-format on
//
// The method is annotated with the comment taken from the diagram above to make
// it more clear which part of the code corresponds to which step.
GPUBuffer* MLTensor::ExportToGPUImpl(webnn::ScopedTrace scoped_trace,
                                     ScriptState* script_state,
                                     ExceptionState& exception_state) {
  if (!gpu_device_) {
    exception_state.ThrowTypeError(kTensorWebGPUInteropUnsupportedError);
    return nullptr;
  }

  // Remote context gets automatically unbound when the execution context
  // destructs.
  if (!remote_tensor_.is_bound()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      kTensorDestroyedError);
    return nullptr;
  }

  if (gpu_buffer_) {
    return gpu_buffer_;
  }

  const uint64_t flow_id = base::RandUint64();
  TRACE_EVENT("webnn", "MLTensor::ExportTensor",
              perfetto::Flow::Global(flow_id));

  if (gpu_device_->IsDestroyed()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      "GPUDevice was lost or destroyed.");
    return nullptr;
  }

  gpu::SyncToken sync_token =
      gpu::WebNNScopedAccess::EndAccess(std::move(webnn_scoped_access_), [&]() {
        gpu::SyncToken release_token =
            ml_context_->GenerateVerifiedReleaseToken();
        // If SyncPointGraphValidation is disabled, we need to flush the command
        // buffer to ensure that the SyncToken has arrived on the GPU process
        // before we attempt to export the tensor to WebGPU.
        if (fallback_to_sync_method_for_export_) {
          remote_tensor_->ExportTensorSync(flow_id,
                                           release_token.release_count());
        } else {
          remote_tensor_->ExportTensor(flow_id, release_token.release_count());
        }
        return release_token;
      });

  auto webgpu_finished_access_callback = blink::BindOnce(
      [](MLTensor* tensor, gpu::ClientSharedImage* shared_image,
         uint64_t flow_id, const gpu::SyncToken& webgpu_finished_access_token) {
        // Update the SyncToken to ensure that we will wait for it even if we
        // immediately destroy the exported tensor.
        shared_image->UpdateDestructionSyncToken(webgpu_finished_access_token);

        // If the tensor is missing, it must be destroyed and cannot be
        // imported again.
        if (!tensor || !tensor->IsValid()) {
          return;
        }

        TRACE_EVENT("webnn", "MLTensor::ImportTensor",
                    perfetto::Flow::Global(flow_id));

        // WaitSyncToken(t3)
        // WebNNTensor::ImportTensor calls WaitSyncToken.
        shared_image->BeginWebNNAccess(
            [&](std::unique_ptr<gpu::WebNNScopedAccess> scoped_access,
                const std::vector<gpu::SyncToken>& sync_tokens) {
              tensor->webnn_scoped_access_ = std::move(scoped_access);
              tensor->remote_tensor_->ImportTensor(
                  flow_id, Vector<gpu::SyncToken>(sync_tokens));
            },
            webgpu_finished_access_token);

        // Resume use of MLTensor.
        tensor->gpu_buffer_.Clear();
      },
      WrapWeakPersistent(this), base::RetainedRef(shared_image_), flow_id);

  // TODO(crbug.com/345352987): use the label from MLTensor.
  const wgpu::BufferDescriptor tensor_buffer_desc = {
      .label = "tensor",
      .usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc |
               wgpu::BufferUsage::CopyDst,
      .size = PackedByteLength(),
  };

  // WaitSyncToken(t2)
  // ClientSharedImage::BeginWebGPUBufferAccess calls WaitSyncToken.
  scoped_refptr<WebGPUMailboxBuffer> mailbox_buffer =
      WebGPUMailboxBuffer::FromExistingSharedImage(
          gpu_device_->GetDawnControlClient(), gpu_device_->GetHandle(),
          tensor_buffer_desc, shared_image_, sync_token,
          std::move(webgpu_finished_access_callback));
  CHECK(mailbox_buffer);

  gpu_buffer_ = MakeGarbageCollected<GPUBuffer>(
      gpu_device_, tensor_buffer_desc.size, std::move(mailbox_buffer),
      String::FromUtf8(tensor_buffer_desc.label));
  return gpu_buffer_;
}

}  // namespace blink
