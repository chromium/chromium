// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_WEBNN_TFLITE_TENSOR_IMPL_TFLITE_H_
#define SERVICES_WEBNN_TFLITE_TENSOR_IMPL_TFLITE_H_

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/types/pass_key.h"
#include "services/webnn/public/cpp/in_renderer_tensor_handle.h"
#include "services/webnn/public/mojom/webnn_tensor.mojom-forward.h"
#include "services/webnn/webnn_tensor_impl.h"

namespace webnn {

class WebNNContextImpl;
struct WebGpuContextProperties;

namespace tflite {

class BufferContent;

// A simple implementation of WebNNTensor which uses normal CPU buffers by
// default. With `webgpu_properties` (the in-renderer LiteRT path over the Dawn
// wire) the tensor is a WebGPU buffer on the context's device instead, unless
// it exceeds the device's buffer limits; see BufferContent.
class TensorImplTflite final : public WebNNTensorImpl {
 public:
  static base::expected<scoped_refptr<WebNNTensorImpl>, mojom::ErrorPtr> Create(
      mojo::PendingAssociatedReceiver<mojom::WebNNTensor> receiver,
      WebNNContextImpl& context,
      mojom::TensorInfoPtr tensor_info,
      const WebGpuContextProperties* webgpu_properties = nullptr);

  TensorImplTflite(mojo::PendingAssociatedReceiver<mojom::WebNNTensor> receiver,
                   WebNNContextImpl& context,
                   mojom::TensorInfoPtr tensor_info,
                   std::unique_ptr<BufferContent> buffer_content,
                   base::PassKey<TensorImplTflite>);

  TensorImplTflite(const TensorImplTflite&) = delete;
  TensorImplTflite& operator=(const TensorImplTflite&) = delete;

  const BufferContent& GetBufferContent() const;
  BufferContent& GetBufferContent();
  void SetBufferContent(std::unique_ptr<BufferContent> buffer_content);

  base::WeakPtr<TensorImplTflite> AsWeakPtr() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return weak_factory_.GetWeakPtr();
  }

  // Replaces a GPU-resident content with a host copy of its bytes. Used for a
  // tensor bound to a graph input that a node running on the CPU also uses:
  // LiteRT would otherwise lock the WebGPU buffer around every run, with a
  // blocking readback, where it reads a host buffer in place. Called before the
  // dispatch that binds the tensor, and blocks until the readback is done (or
  // times out), so that the dispatch never binds the GPU buffer. Returns false
  // if the readback failed, leaving the tensor on the GPU with its data intact;
  // the caller must then not bind it to the position that needed host memory.
  // A no-op returning true for a host tensor.
  [[nodiscard]] bool MoveToHostMemory();

  // Replaces a GPU-resident content with a new zero-filled host content,
  // without reading back its bytes. Used for a tensor bound to such a graph
  // output, whose bytes the dispatch overwrites (a tensor can't be bound as an
  // input and an output of the same dispatch). A no-op for a host tensor.
  void ReplaceWithHostMemory();

 private:
  ~TensorImplTflite() override;

  void ReadTensorImpl(ReadTensorCallback callback) override;
  void WriteTensorImpl(mojo_base::BigBuffer src_buffer) override;
  bool ImportTensorImpl(ScopedAccessPtr access) override;
  void ExportTensorImpl(ScopedAccessPtr access) override;

  std::unique_ptr<BufferContent> buffer_content_
      GUARDED_BY_CONTEXT(sequence_checker_);

  base::WeakPtrFactory<TensorImplTflite> weak_factory_
      GUARDED_BY_CONTEXT(sequence_checker_){this};
};

}  // namespace tflite

}  // namespace webnn

#endif  // SERVICES_WEBNN_TFLITE_TENSOR_IMPL_TFLITE_H_
