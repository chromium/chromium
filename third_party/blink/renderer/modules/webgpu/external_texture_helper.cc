// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/webgpu/external_texture_helper.h"

#include <optional>

#include "base/debug/crash_logging.h"
#include "base/types/expected.h"
#include "cc/paint/paint_recorder.h"
#include "gpu/command_buffer/client/raster_interface.h"
#include "media/base/video_frame.h"
#include "media/base/video_transformation.h"
#include "media/base/video_util.h"
#include "media/gfx/paint_canvas_video_renderer.h"
#include "third_party/angle/include/GLES2/gl2.h"
#include "third_party/blink/renderer/core/html/media/html_video_element.h"
#include "third_party/blink/renderer/modules/webcodecs/video_frame.h"
#include "third_party/blink/renderer/modules/webgpu/dawn_conversions.h"
#include "third_party/blink/renderer/modules/webgpu/gpu_adapter.h"
#include "third_party/blink/renderer/modules/webgpu/gpu_device.h"
#include "third_party/blink/renderer/modules/webgpu/gpu_supported_features.h"
#include "third_party/blink/renderer/modules/webgpu/gpu_texture.h"
#include "third_party/blink/renderer/modules/webgpu/gpu_texture_view.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/graphics/canvas_image_provider.h"
#include "third_party/blink/renderer/platform/graphics/gpu/canvas_utils.h"
#include "third_party/blink/renderer/platform/graphics/gpu/shared_gpu_context.h"
#include "third_party/blink/renderer/platform/graphics/gpu/webgpu_mailbox_texture.h"
#include "third_party/blink/renderer/platform/graphics/gpu/webgpu_shared_image_cache.h"
#include "third_party/blink/renderer/platform/graphics/skia/skia_utils.h"
#include "third_party/blink/renderer/platform/instrumentation/tracing/trace_event.h"
#include "third_party/skia/include/effects/SkColorMatrix.h"
#include "third_party/skia/modules/skcms/skcms.h"
#include "ui/gfx/color_space.h"

namespace blink {
namespace {

wgpu::ExternalTextureRotation FromVideoRotation(media::VideoRotation rotation) {
  switch (rotation) {
    case media::VIDEO_ROTATION_0:
      return wgpu::ExternalTextureRotation::Rotate0Degrees;
    case media::VIDEO_ROTATION_90:
      return wgpu::ExternalTextureRotation::Rotate90Degrees;
    case media::VIDEO_ROTATION_180:
      return wgpu::ExternalTextureRotation::Rotate180Degrees;
    case media::VIDEO_ROTATION_270:
      return wgpu::ExternalTextureRotation::Rotate270Degrees;
  }
  NOTREACHED();
}

// TODO(crbug.com/40227105): Support HDR color space and color range in
// generated wgsl shader to enable all color space for zero-copy path.
bool DstColorSpaceSupportedByZeroCopy(
    PredefinedColorSpace dst_predefined_color_space) {
  switch (dst_predefined_color_space) {
    case PredefinedColorSpace::kSRGB:
    case PredefinedColorSpace::kP3:
      return true;
    default:
      break;
  }
  return false;
}

}  // namespace

std::array<float, 12> GetYUVToRGBMatrix(gfx::ColorSpace color_space,
                                        size_t bit_depth) {
  // Get the appropriate YUV to RGB conversion matrix.
  SkYUVColorSpace src_sk_color_space;
  color_space.ToSkYUVColorSpace(static_cast<int>(bit_depth),
                                &src_sk_color_space);
  SkColorMatrix sk_color_matrix = SkColorMatrix::YUVtoRGB(src_sk_color_space);
  float yuv_matrix[20];
  sk_color_matrix.getRowMajor(yuv_matrix);
  // Only use columns 1-3 (3x3 conversion matrix) and column 5 (bias values)
  return std::array<float, 12>{yuv_matrix[0],  yuv_matrix[1],  yuv_matrix[2],
                               yuv_matrix[4],  yuv_matrix[5],  yuv_matrix[6],
                               yuv_matrix[7],  yuv_matrix[9],  yuv_matrix[10],
                               yuv_matrix[11], yuv_matrix[12], yuv_matrix[14]};
}

ColorSpaceConversionConstants GetColorSpaceConversionConstants(
    gfx::ColorSpace src_color_space,
    gfx::ColorSpace dst_color_space) {
  ColorSpaceConversionConstants color_space_conversion_constants;
  // Get primary matrices for the source and destination color spaces.
  // Multiply the source primary matrix with the inverse destination primary
  // matrix to create a single transformation matrix.
  skcms_Matrix3x3 src_primary_matrix_to_XYZD50;
  skcms_Matrix3x3 dst_primary_matrix_to_XYZD50;
  src_color_space.GetPrimaryMatrix(&src_primary_matrix_to_XYZD50);
  dst_color_space.GetPrimaryMatrix(&dst_primary_matrix_to_XYZD50);

  skcms_Matrix3x3 dst_primary_matrix_from_XYZD50;
  skcms_Matrix3x3_invert(&dst_primary_matrix_to_XYZD50,
                         &dst_primary_matrix_from_XYZD50);

  skcms_Matrix3x3 transform_matrix = skcms_Matrix3x3_concat(
      &dst_primary_matrix_from_XYZD50, &src_primary_matrix_to_XYZD50);
  // From row major matrix to col major matrix
  // SAFETY: skcms_Matrix3x3_concat always creates 3x3 array
  color_space_conversion_constants.gamut_conversion_matrix =
      UNSAFE_BUFFERS(std::array<float, 9>{
          transform_matrix.vals[0][0], transform_matrix.vals[1][0],
          transform_matrix.vals[2][0], transform_matrix.vals[0][1],
          transform_matrix.vals[1][1], transform_matrix.vals[2][1],
          transform_matrix.vals[0][2], transform_matrix.vals[1][2],
          transform_matrix.vals[2][2]});

  // Set constants for source transfer function.
  skcms_TransferFunction src_transfer_fn;
  src_color_space.GetTransferFunction(&src_transfer_fn);
  color_space_conversion_constants.src_transfer_constants =
      std::array<float, 7>{src_transfer_fn.g, src_transfer_fn.a,
                           src_transfer_fn.b, src_transfer_fn.c,
                           src_transfer_fn.d, src_transfer_fn.e,
                           src_transfer_fn.f};

  // Set constants for destination transfer function.
  skcms_TransferFunction dst_transfer_fn;
  dst_color_space.GetInverseTransferFunction(&dst_transfer_fn);
  color_space_conversion_constants.dst_transfer_constants =
      std::array<float, 7>{dst_transfer_fn.g, dst_transfer_fn.a,
                           dst_transfer_fn.b, dst_transfer_fn.c,
                           dst_transfer_fn.d, dst_transfer_fn.e,
                           dst_transfer_fn.f};

  return color_space_conversion_constants;
}

bool IsSameGamutAndGamma(gfx::ColorSpace src_color_space,
                         gfx::ColorSpace dst_color_space) {
  if (src_color_space.GetPrimaryID() == dst_color_space.GetPrimaryID()) {
    skcms_TransferFunction src;
    skcms_TransferFunction dst;
    if (src_color_space.GetTransferFunction(&src) &&
        dst_color_space.GetTransferFunction(&dst)) {
      return (src.a == dst.a && src.b == dst.b && src.c == dst.c &&
              src.d == dst.d && src.e == dst.e && src.f == dst.f &&
              src.g == dst.g);
    }
  }
  return false;
}

ExternalImageErrorMapping GetExternalImageErrorMapping(
    ExternalImageError error) {
  switch (error) {
    case ExternalImageError::kDetachedImageBitmap:
      return {
          DOMExceptionCode::kInvalidStateError,
          GL_INVALID_VALUE,
          "ImageBitmap has been detached.",
      };

    case ExternalImageError::kDetachedImageData:
      return {
          DOMExceptionCode::kInvalidStateError,
          GL_INVALID_VALUE,
          "The source data has been detached.",
      };

    case ExternalImageError::kMissingVideoFrame:
      return {
          DOMExceptionCode::kOperationError,
          GL_NO_ERROR,
          "Failed to import texture from video source that doesn't have "
          "back resource.",
      };

    case ExternalImageError::kMissingVideoSource:
      return {
          DOMExceptionCode::kOperationError,
          GL_NO_ERROR,
          "Missing video source.",
      };

    case ExternalImageError::kNoRenderingContext:
      return {
          DOMExceptionCode::kOperationError,
          GL_NO_ERROR,
          "copyExternalImageToTexture() doesn't support canvas without "
          "rendering context.",
      };

    case ExternalImageError::kOutOfMemory:
      return {
          DOMExceptionCode::kOperationError,
          GL_OUT_OF_MEMORY,
          "Could not get the source image.",
      };

    case ExternalImageError::kPlaceholderCanvas:
      return {
          DOMExceptionCode::kInvalidStateError,
          GL_NO_ERROR,
          "Cannot copy from a canvas that has had "
          "transferControlToOffscreen() called.",
      };

    case ExternalImageError::kTaintedOrigin:
      return {
          DOMExceptionCode::kSecurityError,
          GL_NO_ERROR,
          "The external image is tainted by cross-origin data.",
      };

    case ExternalImageError::kTransferredOffscreenCanvas:
      return {
          DOMExceptionCode::kInvalidStateError,
          GL_INVALID_VALUE,
          "OffscreenCanvas has been transferred.",
      };

    case ExternalImageError::kUnexpectedError:
      return {
          DOMExceptionCode::kOperationError,
          GL_INVALID_VALUE,
          "Could not get the source image.",
      };

    case ExternalImageError::kZeroSizedVideoFrame:
      return {
          DOMExceptionCode::kOperationError,
          GL_NO_ERROR,
          "Cannot import from zero sized video frame.",
      };
  }
}

void ThrowExternalImageError(ExternalImageError error,
                             ExceptionState& exception_state) {
  ExternalImageErrorMapping mapping = GetExternalImageErrorMapping(error);
  if (mapping.dom_exception == DOMExceptionCode::kSecurityError) {
    exception_state.ThrowSecurityError(mapping.message);
  } else {
    exception_state.ThrowDOMException(mapping.dom_exception, mapping.message);
  }
}

base::expected<ExternalTextureSource, ExternalImageError>
GetExternalTextureSourceFromVideoElement(HTMLVideoElement* video) {
  if (!video) {
    return base::unexpected(ExternalImageError::kMissingVideoSource);
  }

  if (video->WouldTaintOrigin()) {
    return base::unexpected(ExternalImageError::kTaintedOrigin);
  }

  scoped_refptr<media::VideoFrame> media_video_frame;
  if (auto* wmp = video->GetWebMediaPlayer()) {
    media_video_frame = wmp->GetCurrentFrameThenUpdate();
  }

  if (!media_video_frame) {
    return base::unexpected(ExternalImageError::kMissingVideoFrame);
  }

  const media::VideoFrame::ID unique_id = media_video_frame->unique_id();
  return ExternalTextureSource{
      .media_video_frame = std::move(media_video_frame),
      .media_video_frame_unique_id = unique_id,
  };
}

base::expected<ExternalTextureSource, ExternalImageError>
GetExternalTextureSourceFromVideoFrame(VideoFrame* frame) {
  if (!frame) {
    return base::unexpected(ExternalImageError::kMissingVideoSource);
  }
  // Tainted blink::VideoFrames are not supposed to be possible.
  DCHECK(!frame->WouldTaintOrigin());

  scoped_refptr<media::VideoFrame> media_video_frame = frame->frame();
  if (!media_video_frame) {
    return base::unexpected(ExternalImageError::kMissingVideoFrame);
  }

  if (media_video_frame->coded_size().IsEmpty()) {
    return base::unexpected(ExternalImageError::kZeroSizedVideoFrame);
  }

  return ExternalTextureSource{
      .media_video_frame = std::move(media_video_frame),
  };
}

std::optional<ExternalTexture> CreateExternalTexture(
    GPUDevice* device,
    PredefinedColorSpace dst_predefined_color_space,
    scoped_refptr<media::VideoFrame> media_video_frame) {
  DCHECK(media_video_frame);
  gfx::ColorSpace src_color_space = media_video_frame->ColorSpace();
  gfx::ColorSpace dst_color_space =
      PredefinedColorSpaceToGfxColorSpace(dst_predefined_color_space);

  // It should be very rare that a frame didn't get a valid colorspace through
  // the guessing process:
  // https://source.chromium.org/chromium/chromium/src/+/main:media/base/video_color_space.cc;l=69;drc=6c9cfff09be8397270b376a4e4407328694e97fa
  // The historical rule for this was to use BT.601 for SD content and BT.709
  // for HD content:
  // https://source.chromium.org/chromium/chromium/src/+/main:media/ffmpeg/ffmpeg_common.cc;l=683;drc=1946212ac0100668f14eb9e2843bdd846e510a1e)
  // We prefer always using BT.709 since SD content in practice is down-scaled
  // HD content, not NTSC broadcast content.
  if (!src_color_space.IsValid()) {
    src_color_space = gfx::ColorSpace::CreateREC709();
  }

  // The source color space passed to Dawn's color space conversion to
  // `dst_color_space`. This may not exactly match the frame's color space
  // (e.g., if reinterpreting BT709_APPLE as sRGB).
  const gfx::ColorSpace conversion_src_color_space =
      src_color_space.GetWithCompatSRGB(gfx::ColorSpace::CompatSRGB::kTransfer);

  // Note that the feature is checked on the adapter and not the device, because
  // we assume that the GPU-process side automatically adds
  // DawnMultiPlanarFormats to the requested extension list (since we don't do
  // it in gpu_device.cc).
  bool device_support_zero_copy = device->GetHandle().GetAdapter().HasFeature(
      wgpu::FeatureName::DawnMultiPlanarFormats);

  wgpu::ExternalTextureDescriptor external_texture_desc = {};

  // Set the ExternalTexture cropSize/Origin and apparentSize. The 0-copy path
  // uses this metadata.
  gfx::Rect visible_rect = media_video_frame->visible_rect();
  gfx::Size natural_size = media_video_frame->natural_size();
  DCHECK(visible_rect.x() >= 0 && visible_rect.y() >= 0 &&
         visible_rect.width() >= 0 && visible_rect.height() >= 0);
  DCHECK(natural_size.width() >= 0 && natural_size.height() >= 0);

  // The visible_rect denotes the part of the coded image that's visible when
  // displaying the frame. For Dawn it is considered as a crop rectangle applied
  // in plane0 (and adapted for plane1 if present).
  external_texture_desc.cropOrigin = {static_cast<uint32_t>(visible_rect.x()),
                                      static_cast<uint32_t>(visible_rect.y())};
  external_texture_desc.cropSize = {
      static_cast<uint32_t>(visible_rect.width()),
      static_cast<uint32_t>(visible_rect.height())};

  // The natural_size is shown as VideoFrame.displayWidth/Height in JS and
  // WebGPU requires that the imported GPUExternalTexture appears to be that
  // size when used in WGSL. It is the apparent size of the texture from the
  // perspective of the WGSL author.
  external_texture_desc.apparentSize = {
      static_cast<uint32_t>(natural_size.width()),
      static_cast<uint32_t>(natural_size.height())};

  // Set ExternalTexture rotation and mirrored state.
  const media::VideoFrameMetadata& metadata = media_video_frame->metadata();
  if (metadata.transformation) {
    external_texture_desc.rotation =
        FromVideoRotation(metadata.transformation->rotation);
    external_texture_desc.mirrored = metadata.transformation->mirrored;
  }

  // TODO(crbug.com/425634684): The SharedMemory buffer check is due to
  // historical reasons, and the SharedImage system should now be able to
  // support zero copy with SharedMemory buffers.
  const bool si_supports_zero_copy =
      media_video_frame->HasSharedImage() &&
      media_video_frame->shared_image()->usage().Has(
          gpu::SHARED_IMAGE_USAGE_WEBGPU_READ) &&
      media_video_frame->shared_image()->GetGpuMemoryBufferType() !=
          gfx::GpuMemoryBufferType::SHARED_MEMORY_BUFFER;
  const bool zero_copy =
      si_supports_zero_copy &&
      media_video_frame->format() == media::PIXEL_FORMAT_NV12 &&
      device_support_zero_copy &&
      DstColorSpaceSupportedByZeroCopy(dst_predefined_color_space);

  TRACE_EVENT_INSTANT(
      TRACE_DISABLED_BY_DEFAULT("webgpu"), "CreateExternalTexture", "zero_copy",
      !!zero_copy, "video_frame", media_video_frame->AsHumanReadableString());
  if (zero_copy) {
    scoped_refptr<WebGPUMailboxTexture> mailbox_texture =
        WebGPUMailboxTexture::FromVideoFrame(
            device->GetDawnControlClient(), device->GetHandle(),
            wgpu::TextureUsage::TextureBinding, media_video_frame);
    if (!mailbox_texture) {
      return {};
    }

    wgpu::TextureViewDescriptor view_desc = {
        .format = wgpu::TextureFormat::R8Unorm,
        .aspect = wgpu::TextureAspect::Plane0Only};
    wgpu::TextureView plane0 =
        mailbox_texture->GetTexture().CreateView(&view_desc);
    view_desc.format = wgpu::TextureFormat::RG8Unorm;
    view_desc.aspect = wgpu::TextureAspect::Plane1Only;
    wgpu::TextureView plane1 =
        mailbox_texture->GetTexture().CreateView(&view_desc);

    // Set Planes for ExternalTexture
    external_texture_desc.plane0 = plane0;
    external_texture_desc.plane1 = plane1;

    std::array<float, 12> yuvToRgbMatrix;
    auto set_matrix = [&]() {
      yuvToRgbMatrix =
          GetYUVToRGBMatrix(src_color_space, media_video_frame->BitDepth());
      external_texture_desc.yuvToRgbConversionMatrix = yuvToRgbMatrix.data();
    };
    // `GetYUVToRGBMatrix` eventually calls into `ToSkYUVColorSpace` which
    // generates DumpWithoutCrashing for RGB matrix.
    if (src_color_space.GetMatrixID() == gfx::ColorSpace::MatrixID::RGB) {
      // Log debug label for a shared image created with YUV color space with an
      // RGB matrix.
      SCOPED_CRASH_KEY_STRING32(
          "ExternalTextureHelper", "SIDebugLabel",
          media_video_frame->shared_image()->debug_label());
      set_matrix();
    } else {
      set_matrix();
    }
    // Decide whether color space conversion could be skipped.
    external_texture_desc.doYuvToRgbConversionOnly =
        IsSameGamutAndGamma(conversion_src_color_space, dst_color_space);

    ColorSpaceConversionConstants color_space_conversion_constants =
        GetColorSpaceConversionConstants(conversion_src_color_space,
                                         dst_color_space);

    external_texture_desc.gamutConversionMatrix =
        color_space_conversion_constants.gamut_conversion_matrix.data();
    external_texture_desc.srcTransferFunctionParameters =
        color_space_conversion_constants.src_transfer_constants.data();
    external_texture_desc.dstTransferFunctionParameters =
        color_space_conversion_constants.dst_transfer_constants.data();

    return ExternalTexture{
        .wgpu_external_texture =
            device->GetHandle().CreateExternalTexture(&external_texture_desc),
        .mailbox_texture = std::move(mailbox_texture),
        .is_zero_copy = true,
    };
  }
  // If the context is lost, the resource provider would be invalid.
  auto context_provider_wrapper = SharedGpuContext::ContextProviderWrapper();
  if (!context_provider_wrapper ||
      context_provider_wrapper->ContextProvider().IsContextLost()) {
    return {};
  }

  // In 0-copy path, uploading shares the whole frame into dawn and apply
  // visible rect and sample from it. For 1-copy path, we should obey the
  // same behaviour similarly:
  // - Get recycle cache with video frame natural size.
  // - Draw video frame visible rect into recycle cache, scaling to natural
  // size if needed.
  // - Reset crop origin and size to fit the entire natural size in
  // ExternalTextureDesc.
  external_texture_desc.cropOrigin = {};
  external_texture_desc.cropSize = {
      static_cast<uint32_t>(natural_size.width()),
      static_cast<uint32_t>(natural_size.height())};

  // Using CopyVideoFrameToSharedImage() is an optional one copy upload path.
  // However, the formats this path supports are quite limited. Check whether
  // the current video frame could be uploaded through this one copy upload
  // path. If not, fallback to drawing the video frame into the shared image.
  // CopyVideoFrameToSharedImage also doesn't support rescaling the image so we
  // cannot use it if the visible_rect isn't the same size as natural_size.
  // TODO(crbug.com/327270287): Expand CopyVideoFrameToSharedImage() to
  // support all valid video frame formats and remove the draw path.
  auto video_renderer = std::make_unique<media::PaintCanvasVideoRenderer>();
  bool use_copy_to_shared_image =
      video_renderer->CanUseCopyVideoFrameToSharedImage(*media_video_frame) &&
      visible_rect.size() == natural_size;

  // Keep original primaries and transfer so neither
  // CopyVideoFrameToSharedImage() nor Paint() converts RGB before Dawn.
  const gfx::ColorSpace resource_color_space =
      src_color_space.GetAsFullRangeRGB();

  // High bit depth formats should also use F16, but do not yet.
  auto format = GetN32FormatForCanvas();
  if (media_video_frame->format() == media::PIXEL_FORMAT_RGBAF16) {
    format = viz::SinglePlaneFormat::kRGBA_F16;
  }

  // Get a recyclable resource for producing WebGPU-compatible shared images.
  // The recyclable resource's color space is the same as source color space
  // with the YUV to RGB transform stripped out since that's handled by the
  // PaintCanvasVideoRenderer.
  std::unique_ptr<WebGpuSharedImageLease> lease =
      device->GetDawnControlClient()->LeaseSharedImage(
          format, natural_size, resource_color_space, kPremul_SkAlphaType);
  if (!lease) {
    return {};
  }

  scoped_refptr<gpu::ClientSharedImage> shared_image = lease->shared_image();

  viz::RasterContextProvider* raster_context_provider =
      context_provider_wrapper->ContextProvider().RasterContextProvider();

  if (use_copy_to_shared_image) {
    // The size of the shared image here is the VideoFrame's natural
    // size, which is guaranteed to be the same size as its visible rect since
    // `use_copy_to_shared_image` is true. Below we are going to copy the
    // contents of that visible rect into the leased
    // SharedImage, completely overwriting the SharedImage.
    gpu::SyncToken sync_token = video_renderer->CopyVideoFrameToSharedImage(
        raster_context_provider, std::move(media_video_frame), shared_image,
        lease->sync_token(), /*use_visible_rect=*/true);
    lease->SetSyncToken(sync_token);
  } else {
    // Delegate video transformation to Dawn.
    if (media_video_frame->HasSharedImage()) {
      if (!raster_context_provider) {
        DLOG(ERROR) << "Unable to process a texture backed VideoFrame w/o a "
                       "RasterContextProvider.";
        return {};
      }
    }

    cc::PaintFlags media_flags;
    media_flags.setAlphaf(1.0f);
    media_flags.setFilterQuality(cc::PaintFlags::FilterQuality::kLow);
    media_flags.setBlendMode(SkBlendMode::kSrc);

    media::PaintCanvasVideoRenderer::PaintParams params;
    params.dest_rect = gfx::RectF(shared_image->size());
    // The Paint call should not do gamut or transfer conversion (only YUV to
    // RGB); Dawn handles conversion to `dst_color_space` when sampling.
    params.compat_srgb = std::nullopt;
    cc::PaintRecorder recorder;
    video_renderer->Paint(media_video_frame.get(), recorder.beginRecording(),
                          media_flags, params, raster_context_provider);
    if (cc::PaintRecord last_recording = recorder.finishRecordingAsPicture();
        last_recording.has_draw_ops()) {
      const bool needs_clear = !lease->is_cleared();
      lease->SetCleared();

      auto& context_provider = context_provider_wrapper->ContextProvider();
      CanvasImageProvider image_provider(
          context_provider.ImageDecodeCache(), shared_image->color_space(),
          shared_image->format(), cc::PlaybackImageProvider::RasterMode::kGpu,
          context_provider_wrapper);

      lease->SetSyncToken(context_provider.RasterInterface()->RasterSharedImage(
          shared_image, lease->sync_token(), std::move(last_recording),
          &image_provider, needs_clear));

      image_provider.ReleaseLockedImages();
      image_provider.UnbindTextureBackedImages();
    }
  }

  // The copy or draw operation above might have encountered GPU context loss.
  if (context_provider_wrapper->ContextProvider().IsContextLost()) {
    return {};
  }

  scoped_refptr<WebGPUMailboxTexture> mailbox_texture =
      WebGPUMailboxTexture::FromWebGpuSharedImageLease(
          device->GetDawnControlClient(), device->GetHandle(),
          wgpu::TextureUsage::TextureBinding, std::move(lease));
  if (!mailbox_texture) {
    return {};
  }

  wgpu::TextureViewDescriptor view_desc = {};
  wgpu::TextureView plane0 =
      mailbox_texture->GetTexture().CreateView(&view_desc);

  // Set plane for ExternalTexture
  external_texture_desc.plane0 = plane0;

  // Decide whether color space conversion could be skipped.
  external_texture_desc.doYuvToRgbConversionOnly =
      IsSameGamutAndGamma(conversion_src_color_space, dst_color_space);

  // Set color space transformation metas for ExternalTexture
  ColorSpaceConversionConstants color_space_conversion_constants =
      GetColorSpaceConversionConstants(conversion_src_color_space,
                                       dst_color_space);

  external_texture_desc.gamutConversionMatrix =
      color_space_conversion_constants.gamut_conversion_matrix.data();
  external_texture_desc.srcTransferFunctionParameters =
      color_space_conversion_constants.src_transfer_constants.data();
  external_texture_desc.dstTransferFunctionParameters =
      color_space_conversion_constants.dst_transfer_constants.data();

  return ExternalTexture{
      .wgpu_external_texture =
          device->GetHandle().CreateExternalTexture(&external_texture_desc),
      .mailbox_texture = std::move(mailbox_texture),
      .is_zero_copy = false,
  };
}

}  // namespace blink
