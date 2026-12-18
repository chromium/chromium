// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/graphics/gpu/xr_frame_transport.h"

#include "base/logging.h"
#include "base/notimplemented.h"
#include "base/task/sequenced_task_runner.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "device/vr/public/mojom/vr_service.mojom-blink.h"
#include "gpu/command_buffer/client/gles2_interface.h"
#include "gpu/command_buffer/client/webgpu_interface.h"
#include "mojo/public/cpp/system/platform_handle.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/platform/graphics/gpu/dawn_control_client_holder.h"
#include "third_party/blink/renderer/platform/graphics/gpu/xr_webgl_drawing_buffer.h"
#include "third_party/blink/renderer/platform/graphics/image_to_buffer_copier.h"
#include "third_party/blink/renderer/platform/mojo/mojo_binding_context.h"
#include "ui/gfx/gpu_fence.h"

namespace blink {

XRFrameTransport::XRFrameTransport(
    ContextLifecycleNotifier* context,
    scoped_refptr<base::SequencedTaskRunner> task_runner)
    : submit_frame_client_receiver_(this, context), task_runner_(task_runner) {}

XRFrameTransport::~XRFrameTransport() = default;

void XRFrameTransport::PresentChange() {
  // Ensure we don't wait for a frame separator fence when rapidly exiting and
  // re-entering presentation, cf. https://crbug.com/855722.
  waiting_for_previous_frame_fence_ = false;
}

void XRFrameTransport::SetTransportOptions(
    device::mojom::blink::XRPresentationTransportOptionsPtr transport_options) {
  transport_options_ = std::move(transport_options);
}

void XRFrameTransport::BindSubmitFrameClient(
    mojo::PendingReceiver<device::mojom::blink::XRPresentationClient>
        receiver) {
  submit_frame_client_receiver_.reset();
  submit_frame_client_receiver_.Bind(std::move(receiver), task_runner_);
}

bool XRFrameTransport::DrawingIntoSharedBuffer() const {
  switch (transport_options_->transport_method) {
    case device::mojom::blink::XRPresentationTransportMethod::
        SUBMIT_AS_TEXTURE_HANDLE:
    case device::mojom::blink::XRPresentationTransportMethod::SUBMIT_AS_TEST:
      return false;
    case device::mojom::blink::XRPresentationTransportMethod::
        DRAW_INTO_TEXTURE_MAILBOX:
      return true;
    default:
      NOTREACHED();
  }
}

bool XRFrameTransport::SupportsTextureArraySharedImages() const {
  return transport_options_ && DrawingIntoSharedBuffer() &&
         transport_options_->supports_texture_array_shared_images;
}

void XRFrameTransport::FramePreImage(XRFrameTransportDelegate* delegate) {
  frame_wait_time_ = base::TimeDelta();

  // If we're expecting a fence for the previous frame and it hasn't arrived
  // yet, wait for it to be received.
  if (waiting_for_previous_frame_fence_) {
    frame_wait_time_ += WaitForGpuFenceReceived();
  }
  // If we have a GpuFence (it may be missing if WaitForIncomingMethodCall
  // failed), send it to the GPU service process and ask it to do an
  // asynchronous server wait.
  if (previous_frame_fence_) {
    delegate->WaitOnFence(previous_frame_fence_.get());
    previous_frame_fence_.reset();
  }
}

void XRFrameTransport::FrameSubmitMissing(
    device::mojom::blink::XRPresentationProvider* vr_presentation_provider,
    gpu::SharedImageExportResult camera_export_result,
    int16_t vr_frame_id) {
  TRACE_EVENT0("gpu", "FrameSubmitMissing");
  // The drawing buffer doesn't need synchronization since this frame is
  // dropped. We only pass camera_export_result to ensure pending reads finish
  // before the device overwrites the camera texture.
  vr_presentation_provider->SubmitFrameMissing(vr_frame_id,
                                               std::move(camera_export_result));
}

bool XRFrameTransport::FrameSubmit(
    device::mojom::blink::XRPresentationProvider* vr_presentation_provider,
    XRFrameTransportDelegate* delegate,
    Vector<XRLayerUpdate> layers,
    gpu::SharedImageExportResult camera_export_result,
    int16_t vr_frame_id) {
  DCHECK(transport_options_);
  CHECK(delegate);

  if (transport_options_->transport_method ==
      device::mojom::blink::XRPresentationTransportMethod::
          SUBMIT_AS_TEXTURE_HANDLE) {
#if BUILDFLAG(IS_WIN)
    TRACE_EVENT0("gpu", "XRFrameTransport::CopyImage");
    if (delegate->IsContextLost()) {
      FrameSubmitMissing(vr_presentation_provider,
                         std::move(camera_export_result), vr_frame_id);
      return false;
    }
    // Update last_transfer_succeeded_ value. This should usually complete
    // without waiting.
    if (transport_options_->wait_for_transfer_notification) {
      WaitForPreviousTransfer();
    }
    // TODO(crbug.com/359418629): This only works because we're restricted to a
    // single layer at the moment.
    CHECK_EQ(layers.size(), 1UL);
    auto [copied_image, sync_token] = delegate->CopyImage(
        layers[0].current_frame_image.get(), last_transfer_succeeded_);

    // We can fail to obtain a shared image if we don't have GPU support, or
    // for some out-of-memory situations.
    // TODO(billorr): Consider whether we should just drop the frame or exit
    // presentation.
    if (!copied_image) {
      FrameSubmitMissing(vr_presentation_provider,
                         std::move(camera_export_result), vr_frame_id);
      // We didn't actually submit anything, so don't set
      // the waiting_for_previous_frame_transfer_ and related state.
      return false;
    }

    vr_presentation_provider->SubmitFrameWithTextureHandle(
        vr_frame_id, copied_image->Export(/*with_buffer_handle=*/true),
        sync_token);
#else
    NOTIMPLEMENTED();
#endif
  } else if (transport_options_->transport_method ==
             device::mojom::blink::XRPresentationTransportMethod::
                 SUBMIT_AS_TEST) {
    CHECK_EQ(layers.size(), 1UL);

    // Conditionally wait for the previous render to finish. A late wait here
    // attempts to overlap work in parallel with the previous frame's
    // rendering. This is used if submitting fully rendered frames to GVR, but
    // is susceptible to bad GPU scheduling if the new frame competes with the
    // previous frame's incomplete rendering.
    if (waiting_for_previous_frame_render_) {
      frame_wait_time_ += WaitForPreviousRenderToFinish();
    }

    // Save a reference to the image to keep it alive until next frame,
    // but first wait for the transfer to finish before overwriting it.
    // Usually this check is satisfied without waiting.
    if (transport_options_->wait_for_transfer_notification) {
      WaitForPreviousTransfer();
    }
    previous_images_.clear();
    for (auto& layer : layers) {
      previous_images_.push_back(std::move(layer.current_frame_image));
    }

    {
      TRACE_EVENT("gpu", "XRFrameTransport::SubmitFrame");
      vr_presentation_provider->SubmitFrame(vr_frame_id, frame_wait_time_);
    }
  } else if (transport_options_->transport_method ==
             device::mojom::blink::XRPresentationTransportMethod::
                 DRAW_INTO_TEXTURE_MAILBOX) {
    TRACE_EVENT0("gpu", "XRFrameTransport::SubmitFrameDrawnIntoTexture");
    if (delegate->IsContextLost()) {
      FrameSubmitMissing(vr_presentation_provider,
                         std::move(camera_export_result), vr_frame_id);
      return false;
    }
    if (waiting_for_previous_frame_render_) {
      frame_wait_time_ += WaitForPreviousRenderToFinish();
    }

    Vector<device::mojom::blink::XRLayerUpdatePtr> mojom_layer_updates;
    mojom_layer_updates.reserve(layers.size());

    for (auto& layer : layers) {
      auto mojom_layer_update = device::mojom::blink::XRLayerUpdate::New();
      mojom_layer_update->layer_id = layer.layer_id;
      if (layer.current_frame_image) {
        delegate->VerifySyncToken(layer.current_frame_image->sync_token);
        mojom_layer_update->shared_image_export_result =
            layer.current_frame_image->shared_image->EndImport(
                layer.current_frame_image->sync_token);
      } else {
        mojom_layer_update->shared_image_export_result =
            gpu::SharedImageExportResult::CreateEmptyResult();
      }
      mojom_layer_updates.push_back(std::move(mojom_layer_update));
    }
    vr_presentation_provider->SubmitFrameDrawnIntoTexture(
        vr_frame_id, std::move(mojom_layer_updates),
        std::move(camera_export_result), frame_wait_time_);
  } else {
    NOTREACHED() << "Unimplemented frame transport method";
  }

  // Set the expected notifications the next frame should wait for.
  waiting_for_previous_frame_transfer_ =
      transport_options_->wait_for_transfer_notification;
  waiting_for_previous_frame_render_ =
      transport_options_->wait_for_render_notification;
  waiting_for_previous_frame_fence_ = transport_options_->wait_for_gpu_fence;
  return true;
}

void XRFrameTransport::OnSubmitFrameTransferred(
    bool success,
    const Vector<device::LayerId>& layer_ids) {
  DVLOG(3) << __func__;
  waiting_for_previous_frame_transfer_ = false;
  last_transfer_succeeded_ = success;

  if (on_submit_frame_transferred_callback_) {
    on_submit_frame_transferred_callback_.Run(success, layer_ids);
  }
}

void XRFrameTransport::RegisterFrameTransferredCallback(
    OnSubmitFrameTransferredCallback callback) {
  on_submit_frame_transferred_callback_ = std::move(callback);
}

void XRFrameTransport::RegisterFrameRenderedCallback(
    base::RepeatingClosure callback) {
  on_submit_frame_rendered_callback_ = std::move(callback);
}

void XRFrameTransport::WaitForPreviousTransfer() {
  DVLOG(3) << __func__ << " Start";
  TRACE_EVENT0("gpu", "waitForPreviousTransferToFinish");
  while (waiting_for_previous_frame_transfer_) {
    if (!submit_frame_client_receiver_.WaitForIncomingCall()) {
      DLOG(ERROR) << __func__ << ": Failed to receive response";
      break;
    }
  }
  DVLOG(3) << __func__ << " Stop";
}

void XRFrameTransport::OnSubmitFrameRendered() {
  DVLOG(3) << __func__;
  waiting_for_previous_frame_render_ = false;
  if (on_submit_frame_rendered_callback_) {
    on_submit_frame_rendered_callback_.Run();
  }
}

base::TimeDelta XRFrameTransport::WaitForPreviousRenderToFinish() {
  DVLOG(3) << __func__ << " Start";
  TRACE_EVENT0("gpu", "waitForPreviousRenderToFinish");
  base::TimeTicks start = base::TimeTicks::Now();
  while (waiting_for_previous_frame_render_) {
    if (!submit_frame_client_receiver_.WaitForIncomingCall()) {
      DLOG(ERROR) << __func__ << ": Failed to receive response";
      break;
    }
  }
  DVLOG(3) << __func__ << " Stop";
  return base::TimeTicks::Now() - start;
}

void XRFrameTransport::OnSubmitFrameGpuFence(gfx::GpuFenceHandle handle) {
  // We just received a GpuFence, unblock WaitForGpuFenceReceived.
  waiting_for_previous_frame_fence_ = false;
  previous_frame_fence_ = std::make_unique<gfx::GpuFence>(std::move(handle));
  if (on_submit_frame_rendered_callback_) {
    on_submit_frame_rendered_callback_.Run();
  }
}

base::TimeDelta XRFrameTransport::WaitForGpuFenceReceived() {
  DVLOG(3) << __func__ << " Start";
  TRACE_EVENT0("gpu", "WaitForGpuFenceReceived");
  base::TimeTicks start = base::TimeTicks::Now();
  while (waiting_for_previous_frame_fence_) {
    if (!submit_frame_client_receiver_.WaitForIncomingCall()) {
      DLOG(ERROR) << __func__ << ": Failed to receive response";
      break;
    }
  }
  DVLOG(3) << __func__ << " Stop";
  return base::TimeTicks::Now() - start;
}

void XRFrameTransport::Trace(Visitor* visitor) const {
  visitor->Trace(submit_frame_client_receiver_);
}

}  // namespace blink
