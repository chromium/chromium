// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_GPU_GPU_API_ACCESS_CONTROLLER_IMPL_H_
#define CONTENT_BROWSER_GPU_GPU_API_ACCESS_CONTROLLER_IMPL_H_

#include <variant>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "content/browser/gpu/gpu_data_manager_impl.h"
#include "content/common/content_export.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/common/child_process_id.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "third_party/blink/public/mojom/gpu/gpu.mojom.h"
#include "url/origin.h"

namespace gpu {
struct GpuFeatureInfo;
}

namespace content {

class RenderFrameHost;

// Browser-side handler for blink::mojom::GpuApiAccessController. Gates
// GPU API access behind PermissionType::GPU when the corresponding API param is
// enabled and either features::kGpuApiPermission is enabled or the GPU is
// flagged with require_gpu_api_permission in the GPU driver bug list.
class CONTENT_EXPORT GpuApiAccessControllerImpl
    : public blink::mojom::GpuApiAccessController {
 public:
  using GpuFeatureInfoProvider =
      base::RepeatingCallback<void(GpuDataManagerImpl::GpuFeatureInfoCallback)>;

  struct WorkerContext {
    ChildProcessId process_id;
    url::Origin origin;
  };

  using Context = std::variant<GlobalRenderFrameHostId, WorkerContext>;

  static void CreateForRenderFrame(
      RenderFrameHost* rfh,
      mojo::PendingReceiver<blink::mojom::GpuApiAccessController> receiver);
  static void CreateForWorker(
      ChildProcessId process_id,
      const url::Origin& origin,
      mojo::PendingReceiver<blink::mojom::GpuApiAccessController> receiver);

  GpuApiAccessControllerImpl(Context context,
                             GpuFeatureInfoProvider gpu_feature_info_provider);
  GpuApiAccessControllerImpl(const GpuApiAccessControllerImpl&) = delete;
  GpuApiAccessControllerImpl& operator=(const GpuApiAccessControllerImpl&) =
      delete;
  ~GpuApiAccessControllerImpl() override;

  // blink::mojom::GpuApiAccessController:
  void RequestWebGpuAccess(RequestWebGpuAccessCallback callback) override;

 private:
  void OnGpuFeatureInfoAvailable(RequestWebGpuAccessCallback callback,
                                 const gpu::GpuFeatureInfo& gpu_feature_info);
  void CheckGpuPermission(RequestWebGpuAccessCallback callback);

  const Context context_;
  const GpuFeatureInfoProvider gpu_feature_info_provider_;

  base::WeakPtrFactory<GpuApiAccessControllerImpl> weak_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_GPU_GPU_API_ACCESS_CONTROLLER_IMPL_H_
