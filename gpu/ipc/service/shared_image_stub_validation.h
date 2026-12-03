// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GPU_IPC_SERVICE_SHARED_IMAGE_STUB_VALIDATION_H_
#define GPU_IPC_SERVICE_SHARED_IMAGE_STUB_VALIDATION_H_

#include "gpu/ipc/service/gpu_ipc_service_export.h"
#include "services/viz/privileged/mojom/gl/gpu_client_type.mojom.h"

namespace gfx {
struct GpuMemoryBufferHandle;
}  // namespace gfx

namespace gpu {
struct SharedImageMetadata;

// Validates SharedImageMetadata received from a client via IPC.
GPU_IPC_SERVICE_EXPORT bool ValidateClientInfo(
    viz::mojom::GpuClientType client_type,
    const SharedImageMetadata& info);

// Validates GpuMemoryBufferHandle received via IPC, based only on handle.
GPU_IPC_SERVICE_EXPORT bool ValidateGpuMemoryBufferHandle(
    viz::mojom::GpuClientType client_type,
    const gfx::GpuMemoryBufferHandle& buffer_handle);

// Validates GpuMemoryBufferHandle received via IPC (as above) and does
// additional checks that handle's metadata matches SharedImageMetadata.
GPU_IPC_SERVICE_EXPORT bool ValidateGpuMemoryBufferHandleWithMetadata(
    viz::mojom::GpuClientType client_type,
    const gfx::GpuMemoryBufferHandle& buffer_handle,
    const SharedImageMetadata& metadata);

}  // namespace gpu

#endif  // GPU_IPC_SERVICE_SHARED_IMAGE_STUB_VALIDATION_H_
