// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/webnn/in_process_context_provider.h"

#include <memory>
#include <utility>

#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "services/webnn/public/mojom/webnn_context_provider.mojom.h"
#include "services/webnn/webnn_context_provider_in_renderer.h"

namespace webnn {

void BindInProcessContextProvider(
    mojo::PendingReceiver<mojom::WebNNContextProvider> receiver,
    mojo::PendingRemote<mojom::WebNNWeightsFileCreator> weights_file_creator,
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    WebGPUContextHelperCallback webgpu_context_helper) {
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<WebNNContextProviderInRenderer>(
          std::move(weights_file_creator), std::move(task_runner),
          std::move(webgpu_context_helper)),
      std::move(receiver));
}

}  // namespace webnn
