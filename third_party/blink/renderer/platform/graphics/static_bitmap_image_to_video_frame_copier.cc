// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/graphics/static_bitmap_image_to_video_frame_copier.h"

#include "base/functional/callback_helpers.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "components/viz/common/resources/shared_image_format_utils.h"
#include "gpu/command_buffer/client/raster_interface.h"
#include "gpu/command_buffer/client/shared_image_interface.h"
#include "gpu/command_buffer/common/capabilities.h"
#include "gpu/command_buffer/common/shared_image_capabilities.h"
#include "media/base/video_frame.h"
#include "media/base/video_util.h"
#include "third_party/blink/public/platform/web_graphics_context_3d_provider.h"
#include "third_party/blink/renderer/platform/graphics/static_bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/web_graphics_context_3d_provider_wrapper.h"
#include "third_party/blink/renderer/platform/graphics/web_graphics_context_3d_video_frame_pool.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/libyuv/include/libyuv.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "ui/gfx/color_space.h"

namespace blink {

StaticBitmapImageToVideoFrameCopier::StaticBitmapImageToVideoFrameCopier(
    bool accelerated_frame_pool_enabled)
    : accelerated_frame_pool_enabled_(accelerated_frame_pool_enabled),
      weak_ptr_factory_(this) {}

StaticBitmapImageToVideoFrameCopier::~StaticBitmapImageToVideoFrameCopier() =
    default;

WebGraphicsContext3DVideoFramePool*
StaticBitmapImageToVideoFrameCopier::GetAcceleratedVideoFramePool(
    base::WeakPtr<blink::WebGraphicsContext3DProviderWrapper>
        context_provider) {
  if (accelerated_frame_pool_enabled_ && !accelerated_frame_pool_) {
    accelerated_frame_pool_ =
        std::make_unique<WebGraphicsContext3DVideoFramePool>(
            context_provider, media::PIXEL_FORMAT_NV12);
  }
  return accelerated_frame_pool_.get();
}

void StaticBitmapImageToVideoFrameCopier::Convert(
    scoped_refptr<StaticBitmapImage> image,
    bool can_discard_alpha,
    base::WeakPtr<blink::WebGraphicsContext3DProviderWrapper>
        context_provider_wrapper,
    FrameReadyCallback callback) {
  can_discard_alpha_ = can_discard_alpha;
  if (!image || !image->IsValid()) {
    return;
  }

  const auto size = image->PreferredDisplaySize();
  if (!media::VideoFrame::IsValidSize(size, gfx::Rect(size), size)) {
    DVLOG(1) << __func__ << " received frame with invalid size "
             << size.ToString();
    return;
  }

  if (!image->HasDefaultOrientation()) {
    // Bypass direct SkImage wrapping and async GPU readback paths, which do not
    // apply lazy EXIF orientation transforms.
    ReadARGBPixelsSync(image, std::move(callback));
    return;
  }

  // We might need to convert the frame into I420 pixel format, and 1x1 frame
  // can't be read back into I420.
  const bool too_small_for_i420 = image->width() == 1 || image->height() == 1;
  if (!image->IsTextureBacked()) {
    // Initially try accessing pixels directly if they are in memory.
    sk_sp<SkImage> sk_image = image->PaintImageForCurrentFrame().GetSwSkImage();
    if (sk_image->alphaType() != kPremul_SkAlphaType) {
      const gfx::Size sk_image_size(sk_image->width(), sk_image->height());
      auto sk_image_video_frame = media::CreateFromSkImage(
          std::move(sk_image), gfx::Rect(sk_image_size), sk_image_size,
          base::TimeDelta());
      if (sk_image_video_frame) {
        std::move(callback).Run(std::move(sk_image_video_frame));
        return;
      }
    }

    // Copy the pixels into memory synchronously. This call may block the main
    // render thread.
    ReadARGBPixelsSync(image, std::move(callback));
    return;
  }

  if (!context_provider_wrapper) {
    DLOG(ERROR) << "Context lost, skipping frame";
    return;
  }

  auto& context_provider = context_provider_wrapper->ContextProvider();

  // Readback to YUV is only used when result is opaque.
  const bool result_is_opaque = image->IsOpaque() || can_discard_alpha_;

  const bool supports_yuv_readback =
      context_provider.GetCapabilities().supports_yuv_readback;
  // If Skia can render into any YUV format, supports_yuv_readback must also be
  // true.
  auto* sii = context_provider.SharedImageInterface();
  CHECK(!sii || sii->GetCapabilities().skia_writable_yuv_formats.empty() ||
        supports_yuv_readback);

  // Try async reading if image is texture backed.
  if (!too_small_for_i420 && result_is_opaque && supports_yuv_readback) {
    // Split the callback so it can be used for both the GMB frame pool copy and
    // ReadYUVPixelsAsync fallback paths.
    auto split_callback = base::SplitOnceCallback(std::move(callback));
    if (accelerated_frame_pool_enabled_) {
      if (!accelerated_frame_pool_) {
        accelerated_frame_pool_ =
            std::make_unique<WebGraphicsContext3DVideoFramePool>(
                context_provider_wrapper, media::PIXEL_FORMAT_NV12);
      }
      if (accelerated_frame_pool_->CopyRGBATextureToVideoFrame(
              gfx::Size(image->width(), image->height()),
              image->GetSharedImage(), image->GetSyncToken(),
              gfx::ColorSpace::CreateREC709(),
              std::move(split_callback.first))) {
        TRACE_EVENT1("blink", "StaticBitmapImageToVideoFrameCopier::Convert",
                     "accelerated_frame_pool_copy", true);
        // Early out on success, otherwise fallback to ReadYUVPixelsAsync path.
        return;
      }
    }
    ReadYUVPixelsAsync(image, &context_provider,
                       std::move(split_callback.second));
  } else {
    ReadARGBPixelsAsync(image, &context_provider, std::move(callback));
  }

  TRACE_EVENT1("blink", "StaticBitmapImageToVideoFrameCopier::Convert",
               "accelerated_frame_pool_copy", false);
}

void StaticBitmapImageToVideoFrameCopier::ReadARGBPixelsSync(
    scoped_refptr<StaticBitmapImage> image,
    FrameReadyCallback callback) {
  DCHECK_CALLED_ON_VALID_THREAD(main_render_thread_checker_);

  // `PaintImageForCurrentFrame()` on an `AcceleratedStaticBitmapImage` may
  // re-establish `SharedGpuContext`, synchronously running queued GPU channel
  // callbacks that trigger Oilpan sweeping and destroy our owner (and `this`).
  auto weak_this = weak_ptr_factory_.GetWeakPtr();
  PaintImage paint_image = image->PaintImageForCurrentFrame();
  if (!weak_this) {
    return;
  }
  const gfx::Size image_size = image->PreferredDisplaySize();
  const bool is_opaque = paint_image.IsOpaque();
  const media::VideoPixelFormat temp_argb_pixel_format =
      media::VideoPixelFormatFromSkColorType(kN32_SkColorType, is_opaque);
  scoped_refptr<media::VideoFrame> temp_argb_frame = frame_pool_.CreateFrame(
      temp_argb_pixel_format, image_size, gfx::Rect(image_size), image_size,
      base::TimeDelta());
  if (!temp_argb_frame) {
    DLOG(ERROR) << "Couldn't allocate video frame";
    return;
  }
  SkImageInfo image_info = SkImageInfo::MakeN32(
      image_size.width(), image_size.height(),
      is_opaque ? kPremul_SkAlphaType : kUnpremul_SkAlphaType);
  const SkPixmap pixmap(
      image_info,
      temp_argb_frame->GetWritableVisibleData(media::VideoFrame::Plane::kARGB),
      temp_argb_frame->stride(media::VideoFrame::Plane::kARGB));
  if (!image->ReadPixelsWithOrientation(pixmap)) {
    DLOG(ERROR) << "Couldn't read pixels from PaintImage";
    return;
  }
  // `ReadPixelsWithOrientation()` also calls `PaintImageForCurrentFrame()`,
  // which may destroy `this` as noted above.
  if (!weak_this) {
    return;
  }
  temp_argb_frame->set_color_space(gfx::ColorSpace::CreateSRGB());
  std::move(callback).Run(std::move(temp_argb_frame));
}

void StaticBitmapImageToVideoFrameCopier::ReadARGBPixelsAsync(
    scoped_refptr<StaticBitmapImage> image,
    blink::WebGraphicsContext3DProvider* context_provider,
    FrameReadyCallback callback) {
  DCHECK_CALLED_ON_VALID_THREAD(main_render_thread_checker_);
  DCHECK(context_provider);

  const media::VideoPixelFormat temp_argb_pixel_format =
      media::VideoPixelFormatFromSkColorType(kN32_SkColorType,
                                             /*is_opaque = */ false);
  const gfx::Size image_size(image->width(), image->height());
  scoped_refptr<media::VideoFrame> temp_argb_frame = frame_pool_.CreateFrame(
      temp_argb_pixel_format, image_size, gfx::Rect(image_size), image_size,
      base::TimeDelta());
  if (!temp_argb_frame) {
    DLOG(ERROR) << "Couldn't allocate video frame";
    return;
  }

  static_assert(kN32_SkColorType == kRGBA_8888_SkColorType ||
                    kN32_SkColorType == kBGRA_8888_SkColorType,
                "CanvasCaptureHandler::ReadARGBPixelsAsync supports only "
                "kRGBA_8888_SkColorType and kBGRA_8888_SkColorType.");
  const SkPixmap dst_pixmap =
      temp_argb_frame->GetWritableVisibleRGBPlanePixmap().value_or(SkPixmap());
  auto shared_image = image->GetSharedImage();
  GrSurfaceOrigin image_origin = shared_image->surface_origin();
  gfx::Point src_point;
  DCHECK(context_provider->RasterInterface());
  std::unique_ptr<gpu::RasterScopedAccess> ri_access =
      shared_image->BeginRasterAccess(context_provider->RasterInterface(),
                                      image->GetSyncToken(), /*readonly=*/true);
  context_provider->RasterInterface()->ReadbackARGBPixelsAsync(
      shared_image->mailbox(), image_origin, image_size, src_point, dst_pixmap,
      blink::BindOnce(
          &StaticBitmapImageToVideoFrameCopier::OnARGBPixelsReadAsync,
          weak_ptr_factory_.GetWeakPtr(), image, temp_argb_frame,
          std::move(callback)));
  gpu::RasterScopedAccess::EndAccess(std::move(ri_access));
}

void StaticBitmapImageToVideoFrameCopier::ReadYUVPixelsAsync(
    scoped_refptr<StaticBitmapImage> image,
    blink::WebGraphicsContext3DProvider* context_provider,
    FrameReadyCallback callback) {
  DCHECK_CALLED_ON_VALID_THREAD(main_render_thread_checker_);
  DCHECK(context_provider);

  // Our ReadbackYUVPixelsAsync() implementations either cut off odd pixels or
  // simply fail. So, there is no point even trying reading odd sized images
  // into I420.
  const gfx::Size image_size(image->width() & ~1u, image->height() & ~1u);
  scoped_refptr<media::VideoFrame> output_frame = frame_pool_.CreateFrame(
      media::PIXEL_FORMAT_I420, image_size, gfx::Rect(image_size), image_size,
      base::TimeDelta());
  if (!output_frame) {
    DLOG(ERROR) << "Couldn't allocate video frame";
    return;
  }
  // TODO(crbug.com/40261346): This is not accurate. The GPU process uses the
  // Rec. 601 matrix and limited range, but does not change the primaries or
  // transfer function of the source, so the actual color space is
  // `shared_image->color_space().GetWithMatrixAndRange(SMPTE170M, LIMITED)`.
  output_frame->set_color_space(gfx::ColorSpace::CreateREC601());

  auto shared_image = image->GetSharedImage();
  std::unique_ptr<gpu::RasterScopedAccess> ri_access =
      shared_image->BeginRasterAccess(context_provider->RasterInterface(),
                                      image->GetSyncToken(), /*readonly=*/true);
  context_provider->RasterInterface()->ReadbackYUVPixelsAsync(
      shared_image->mailbox(), gfx::Rect(image_size),
      shared_image->surface_origin() != kTopLeft_GrSurfaceOrigin,
      output_frame->GetWritableVisibleSkYUVAPixmaps(),
      output_frame->ColorSpace().GetAsFullRangeRGB().ToSkColorSpace(),
      blink::BindOnce(&StaticBitmapImageToVideoFrameCopier::OnReleaseMailbox,
                      weak_ptr_factory_.GetWeakPtr(), image),
      blink::BindOnce(
          &StaticBitmapImageToVideoFrameCopier::OnYUVPixelsReadAsync,
          weak_ptr_factory_.GetWeakPtr(), output_frame, std::move(callback)));
  gpu::RasterScopedAccess::EndAccess(std::move(ri_access));
}

void StaticBitmapImageToVideoFrameCopier::OnARGBPixelsReadAsync(
    scoped_refptr<StaticBitmapImage> image,
    scoped_refptr<media::VideoFrame> argb_frame,
    FrameReadyCallback callback,
    bool success) {
  DCHECK_CALLED_ON_VALID_THREAD(main_render_thread_checker_);
  if (!success) {
    DLOG(ERROR) << "Couldn't read SkImage using async callback";
    // Async reading is not supported on some platforms, see
    // http://crbug.com/788386.
    ReadARGBPixelsSync(image, std::move(callback));
    return;
  }
  argb_frame->set_color_space(gfx::ColorSpace::CreateSRGB());
  std::move(callback).Run(std::move(argb_frame));
}

void StaticBitmapImageToVideoFrameCopier::OnYUVPixelsReadAsync(
    scoped_refptr<media::VideoFrame> yuv_frame,
    FrameReadyCallback callback,
    bool success) {
  DCHECK_CALLED_ON_VALID_THREAD(main_render_thread_checker_);

  if (!success) {
    DLOG(ERROR) << "Couldn't read SkImage using async callback";
    return;
  }
  std::move(callback).Run(yuv_frame);
}

void StaticBitmapImageToVideoFrameCopier::OnReleaseMailbox(
    scoped_refptr<StaticBitmapImage> image) {
  // All shared image operations have been completed, stop holding the ref.
  image = nullptr;
}

}  // namespace blink
