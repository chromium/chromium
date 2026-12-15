// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_WEBNN_IN_PROCESS_CONTEXT_PROVIDER_H_
#define SERVICES_WEBNN_IN_PROCESS_CONTEXT_PROVIDER_H_

#include "base/component_export.h"
#include "base/memory/scoped_refptr.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "services/webnn/public/cpp/webgpu_context_properties.h"
#include "services/webnn/public/mojom/webnn_context_provider.mojom-forward.h"

namespace webnn {

// The provider is owned by the receiver and runs on the calling sequence.
COMPONENT_EXPORT(WEBNN_SERVICE)
void BindInProcessContextProvider(
    mojo::PendingReceiver<mojom::WebNNContextProvider> receiver,
    mojo::PendingRemote<mojom::WebNNWeightsFileCreator> weights_file_creator,
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    WebGPUContextHelperCallback webgpu_context_helper = {});

}  // namespace webnn

#endif  // SERVICES_WEBNN_IN_PROCESS_CONTEXT_PROVIDER_H_
