// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/gpu/gpu_api_access_controller_impl.h"

#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/self_deleting.h"
#include "content/browser/gpu/gpu_process_host.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/document_service.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_descriptor_util.h"
#include "content/public/browser/permission_request_description.h"
#include "content/public/browser/permission_result.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/common/content_features.h"
#include "gpu/config/gpu_driver_bug_workaround_type.h"
#include "gpu/config/gpu_feature_info.h"
#include "gpu/config/gpu_util.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom.h"

namespace content {

namespace {

void RunWhenGpuFeatureInfoAvailableFromSingleton(
    GpuDataManagerImpl::GpuFeatureInfoCallback callback) {
  auto* gpu_data_manager = GpuDataManagerImpl::GetInstance();
  if (gpu_data_manager->GpuAccessAllowed(nullptr)) {
    if (!GpuProcessHost::Get(GPU_PROCESS_KIND_SANDBOXED,
                             /*force_create=*/true)) {
      DLOG(WARNING) << "No GPU process launched; cannot fetch GpuFeatureInfo.";
      std::move(callback).Run(gpu::ComputeGpuFeatureInfoWithNoGpu());
      return;
    }
  }
  gpu_data_manager->RunWhenGpuFeatureInfoAvailable(std::move(callback));
}

class FrameGpuApiAccessController final
    : public DocumentService<blink::mojom::GpuApiAccessController> {
 public:
  FrameGpuApiAccessController(
      RenderFrameHost& render_frame_host,
      mojo::PendingReceiver<blink::mojom::GpuApiAccessController> receiver,
      GpuApiAccessControllerImpl::GpuFeatureInfoProvider provider,
      base::SelfDeletingPassKey key)
      : DocumentService(render_frame_host, std::move(receiver), key),
        impl_(render_frame_host.GetGlobalId(), std::move(provider)) {}

  // blink::mojom::GpuApiAccessController:
  void RequestWebGpuAccess(RequestWebGpuAccessCallback callback) override {
    impl_.RequestWebGpuAccess(std::move(callback));
  }

 private:
  ~FrameGpuApiAccessController() override = default;

  GpuApiAccessControllerImpl impl_;
};

}  // namespace

// static
void GpuApiAccessControllerImpl::CreateForRenderFrame(
    RenderFrameHost* rfh,
    mojo::PendingReceiver<blink::mojom::GpuApiAccessController> receiver) {
  CHECK(rfh);
  // Lifetime is bound to `rfh`'s current document and the Mojo pipe.
  base::MakeSelfDeleting<FrameGpuApiAccessController>(
      *rfh, std::move(receiver),
      base::BindRepeating(&RunWhenGpuFeatureInfoAvailableFromSingleton));
}

// static
void GpuApiAccessControllerImpl::CreateForWorker(
    ChildProcessId process_id,
    const url::Origin& origin,
    mojo::PendingReceiver<blink::mojom::GpuApiAccessController> receiver) {
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<GpuApiAccessControllerImpl>(
          WorkerContext{process_id, origin},
          base::BindRepeating(&RunWhenGpuFeatureInfoAvailableFromSingleton)),
      std::move(receiver));
}

GpuApiAccessControllerImpl::GpuApiAccessControllerImpl(
    Context context,
    GpuFeatureInfoProvider gpu_feature_info_provider)
    : context_(std::move(context)),
      gpu_feature_info_provider_(std::move(gpu_feature_info_provider)) {}

GpuApiAccessControllerImpl::~GpuApiAccessControllerImpl() = default;

void GpuApiAccessControllerImpl::RequestWebGpuAccess(
    RequestWebGpuAccessCallback callback) {
  if (base::FeatureList::IsEnabled(features::kGpuApiPermission) &&
      features::kGpuApiPermissionWebGPU.Get()) {
    CheckGpuPermission(std::move(callback));
    return;
  }

  gpu_feature_info_provider_.Run(
      base::BindOnce(&GpuApiAccessControllerImpl::OnGpuFeatureInfoAvailable,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

void GpuApiAccessControllerImpl::OnGpuFeatureInfoAvailable(
    RequestWebGpuAccessCallback callback,
    const gpu::GpuFeatureInfo& gpu_feature_info) {
  if (!gpu_feature_info.IsWorkaroundEnabled(gpu::REQUIRE_GPU_API_PERMISSION)) {
    std::move(callback).Run(/*allowed=*/true);
    return;
  }

  CheckGpuPermission(std::move(callback));
}

void GpuApiAccessControllerImpl::CheckGpuPermission(
    RequestWebGpuAccessCallback callback) {
  auto descriptor =
      PermissionDescriptorUtil::CreatePermissionDescriptorForPermissionType(
          blink::PermissionType::GPU);

  if (const auto* rfh_id = std::get_if<GlobalRenderFrameHostId>(&context_)) {
    // Fail closed if the frame was destroyed while waiting for GpuFeatureInfo.
    RenderFrameHost* rfh = RenderFrameHost::FromID(*rfh_id);
    if (!rfh) {
      std::move(callback).Run(/*allowed=*/false);
      return;
    }
    rfh->GetBrowserContext()
        ->GetPermissionController()
        ->RequestPermissionFromCurrentDocument(
            rfh,
            PermissionRequestDescription(std::move(descriptor),
                                         rfh->HasTransientUserActivation()),
            base::BindOnce(
                [](RequestWebGpuAccessCallback cb, PermissionResult result) {
                  std::move(cb).Run(result.status ==
                                    blink::mojom::PermissionStatus::GRANTED);
                },
                std::move(callback)));
    return;
  }

  // Fail closed if the worker process exited while waiting for GpuFeatureInfo.
  const auto& worker = std::get<WorkerContext>(context_);
  RenderProcessHost* rph = RenderProcessHost::FromID(worker.process_id);
  if (!rph) {
    std::move(callback).Run(/*allowed=*/false);
    return;
  }
  const bool allowed =
      rph->GetBrowserContext()
          ->GetPermissionController()
          ->GetPermissionStatusForWorker(descriptor, rph, worker.origin) ==
      blink::mojom::PermissionStatus::GRANTED;
  std::move(callback).Run(allowed);
}

}  // namespace content
