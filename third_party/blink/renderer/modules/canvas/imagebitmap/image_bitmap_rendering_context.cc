// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/canvas/imagebitmap/image_bitmap_rendering_context.h"

#include <utility>

#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "build/build_config.h"
#include "cc/layers/texture_layer.h"
#include "cc/paint/paint_canvas.h"
#include "cc/paint/paint_flags.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "components/viz/common/resources/shared_image_format_utils.h"
#include "components/viz/common/resources/transferable_resource.h"
#include "gpu/command_buffer/client/gles2_interface.h"
#include "gpu/command_buffer/client/shared_image_interface.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/common/sync_token.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/public/platform/web_graphics_context_3d_provider.h"
#include "third_party/blink/public/platform/web_graphics_shared_image_interface_provider.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_htmlcanvaselement_offscreencanvas.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_offscreen_rendering_context.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_rendering_context.h"
#include "third_party/blink/renderer/core/imagebitmap/image_bitmap.h"
#include "third_party/blink/renderer/core/offscreencanvas/offscreen_canvas.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/graphics/accelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/canvas_non_2d_resource_provider.h"
#include "third_party/blink/renderer/platform/graphics/gpu/shared_gpu_context.h"
#include "third_party/blink/renderer/platform/graphics/graphics_context.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_image.h"
#include "third_party/blink/renderer/platform/graphics/static_bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/unaccelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "third_party/skia/include/core/SkSurface.h"

namespace blink {

namespace {

// Draws `source` into `canvas`, applying `source`'s EXIF orientation when
// non-default. Set `preserve_hdr_values` to true only when copying into a
// destination with the same color space and HDR metadata as `source`.
void DrawImageWithOrientation(cc::PaintCanvas& canvas,
                              StaticBitmapImage& source,
                              const gfx::Size& target_size,
                              bool preserve_hdr_values) {
  cc::PaintFlags paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  if (preserve_hdr_values) {
    // Same-color-space raster copy: disable HDR headroom tone-mapping so
    // PQ/HLG pixel values are preserved verbatim under the copied metadata.
    paint.setTargetedHdrHeadroom(
        cc::PaintFlags::TargetedHdrHeadroom::kDisableEverything);
  }
  if (!source.HasDefaultOrientation()) {
    ImageDrawOptions draw_options;
    draw_options.respect_orientation = kRespectImageOrientation;
    source.Draw(&canvas, paint, gfx::RectF(gfx::SizeF(target_size)),
                gfx::RectF(gfx::SizeF(source.Size())), draw_options);
  } else {
    canvas.drawImage(source.PaintImageForCurrentFrame(), 0, 0,
                     SkSamplingOptions(), &paint);
  }
}

}  // namespace

// static
scoped_refptr<StaticBitmapImage> ImageBitmapRenderingContext::MakeAccelerated(
    const scoped_refptr<StaticBitmapImage>& source,
    base::WeakPtr<WebGraphicsContext3DProviderWrapper>
        context_provider_wrapper) {
  if (source->IsTextureBacked() && !source->IsValid()) {
    // Cannot export or rasterize a texture-backed image whose GPU context was
    // lost.
    return nullptr;
  }

  bool can_use_source_directly =
      source->IsTextureBacked() && source->HasDefaultOrientation();
#if BUILDFLAG(IS_MAC)
  //  On MacOS, if |source| doesn't have SCANOUT usage, it is worth copying it
  //  to a new buffer with the SCANOUT even when |source| is
  //  already on the GPU, to keep using delegated compositing.
  can_use_source_directly =
      can_use_source_directly &&
      source->GetSharedImage()->usage().Has(gpu::SHARED_IMAGE_USAGE_SCANOUT);
#endif

  if (can_use_source_directly) {
    return source;
  }

#if BUILDFLAG(IS_LINUX)
  // TODO(b/330865436): On Linux, CreateFromRaster() doesn't always check
  // for SCANOUT support correctly on X11 and it's never supported in
  // practice. Therefore, don't include it until this flow is reworked.
  constexpr gpu::SharedImageUsageSet kSharedImageUsageFlags =
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ;
#else
  // Always request gpu::SHARED_IMAGE_USAGE_SCANOUT when using gpu compositing,
  // if possible. This is safe because the prerequisite capabilities are checked
  // downstream in AcceleratedStaticBitmapImage::CreateFromRaster().
  constexpr gpu::SharedImageUsageSet kSharedImageUsageFlags =
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ | gpu::SHARED_IMAGE_USAGE_SCANOUT;
#endif  // BUILDFLAG(IS_LINUX)
  const gfx::Size target_size = source->PreferredDisplaySize();
  // GPU rasterization always produces premultiplied output for non-opaque
  // sources; kUnpremul_SkAlphaType is rejected by Skia GPU surfaces.
  const SkAlphaType dest_alpha_type =
      source->GetAlphaType() == kOpaque_SkAlphaType ? kOpaque_SkAlphaType
                                                    : kPremul_SkAlphaType;
  auto image = AcceleratedStaticBitmapImage::CreateFromRaster(
      target_size, source->GetSharedImageFormat(), dest_alpha_type,
      source->GetColorSpace(), source->GetHdrMetadata(),
      context_provider_wrapper, kSharedImageUsageFlags,
      [&source, &target_size](cc::PaintCanvas& canvas) {
        DrawImageWithOrientation(canvas, *source, target_size,
                                 /*preserve_hdr_values=*/true);
      });
  if (image) {
    image->SetOriginClean(source->OriginClean());
  }
  return image;
}

ImageBitmapRenderingContext::ImageBitmapRenderingContext(
    CanvasRenderingContextHost* host,
    const CanvasContextCreationAttributesCore& attrs)
    : CanvasRenderingContext(host, attrs, CanvasRenderingAPI::kBitmaprenderer),
      is_opaque_(!attrs.alpha) {
  layer_ = cc::TextureLayer::Create(this);
  layer_->SetIsDrawable(true);
  layer_->SetHitTestable(true);
  if (is_opaque_) {
    layer_->SetContentsOpaque(true);
    layer_->SetBlendBackgroundColor(false);
  }
  host->InitializeLayerWithCSSProperties(layer_.get());
}

ImageBitmapRenderingContext::~ImageBitmapRenderingContext() = default;

V8UnionHTMLCanvasElementOrOffscreenCanvas::Ret
ImageBitmapRenderingContext::getHTMLOrOffscreenCanvas(
    ScriptState* script_state) const {
  if (Host()->IsOffscreenCanvas()) {
    return V8UnionHTMLCanvasElementOrOffscreenCanvas::Ret(
        script_state, static_cast<OffscreenCanvas*>(Host()));
  }
  return V8UnionHTMLCanvasElementOrOffscreenCanvas::Ret(
      script_state, static_cast<HTMLCanvasElement*>(Host()));
}

base::ByteSize ImageBitmapRenderingContext::AllocatedBufferSize() const {
  if (!IsPaintable()) {
    return base::ByteSize();
  }
  base::ByteSize result = image_->EstimatedSizeInBytes();
  if (resource_provider_for_offscreen_canvas_) {
    result += resource_provider_for_offscreen_canvas_->EstimatedSizeInBytes();
  }
  return result;
}

void ImageBitmapRenderingContext::Stop() {
  image_ = nullptr;
  disposed_ = true;
  if (layer_) {
    layer_->ClearClient();
    layer_ = nullptr;
  }
}

scoped_refptr<StaticBitmapImage>
ImageBitmapRenderingContext::PaintRenderingResultsToSnapshot(
    SourceDrawingBuffer source_buffer) {
  return GetImage();
}

void ImageBitmapRenderingContext::Dispose() {
  Stop();
  resource_provider_for_offscreen_canvas_.reset();
  CanvasRenderingContext::Dispose();
}

void ImageBitmapRenderingContext::SetImageInternal(
    scoped_refptr<StaticBitmapImage> image) {
  if (disposed_) {
    return;
  }
  // There could be the case that the current PaintImage is null, meaning
  // that something went wrong during the creation of the image and we should
  // not try and setImage with it
  if (image && !image->PaintImageForCurrentFrame()) {
    return;
  }

  image_ = std::move(image);
  if (image_) {
    const bool image_is_opaque = image_->IsOpaque();
    if (is_opaque_) {
      // If we in opaque mode but image might have transparency we need to
      // ensure its opacity is not used.
      layer_->SetForceTextureToOpaque(!image_is_opaque);
    } else {
      layer_->SetContentsOpaque(image_is_opaque);
      layer_->SetBlendBackgroundColor(!image_is_opaque);
    }
  }
  has_presented_since_last_set_image_ = false;
}

void ImageBitmapRenderingContext::ResetInternalBitmapToBlackTransparent(
    int width,
    int height) {
  SkBitmap black_bitmap;
  if (black_bitmap.tryAllocN32Pixels(width, height)) {
    black_bitmap.eraseARGB(0, 0, 0, 0);
    auto image = SkImages::RasterFromBitmap(black_bitmap);
    if (image) {
      auto bitmap = UnacceleratedStaticBitmapImage::Create(image);
      bitmap->SetOriginClean(!Host() || Host()->OriginClean());
      SetImageInternal(std::move(bitmap));
    }
  }
}

void ImageBitmapRenderingContext::SetImage(ImageBitmap* image_bitmap) {
  DCHECK(!image_bitmap || !image_bitmap->IsNeutered());

  // According to the standard TransferFromImageBitmap(null) has to reset the
  // internal bitmap and create a black transparent one.
  if (image_bitmap) {
    SetImageInternal(image_bitmap->BitmapImage());
  } else {
    ResetInternalBitmapToBlackTransparent(Host()->width(), Host()->height());
  }

  DidDraw(CanvasPerformanceMonitor::DrawType::kOther);

  if (image_bitmap) {
    image_bitmap->close();
  }
  Host()->UpdateMemoryUsage();
}

scoped_refptr<StaticBitmapImage> ImageBitmapRenderingContext::GetImage() {
  return image_;
}

scoped_refptr<StaticBitmapImage>
ImageBitmapRenderingContext::GetImageAndResetInternal() {
  if (!image_) {
    return nullptr;
  }
  scoped_refptr<StaticBitmapImage> copy_image = image_;

  const gfx::Size reset_size = copy_image->PreferredDisplaySize();
  ResetInternalBitmapToBlackTransparent(reset_size.width(),
                                        reset_size.height());

  return copy_image;
}

void ImageBitmapRenderingContext::SetUV(const gfx::PointF& left_top,
                                        const gfx::PointF& right_bottom) {
  if (disposed_) {
    return;
  }
  layer_->SetUV(left_top, right_bottom);
}

cc::Layer* ImageBitmapRenderingContext::CcLayer() const {
  return layer_ ? layer_.get() : nullptr;
}

bool ImageBitmapRenderingContext::PrepareTransferableResource(
    viz::TransferableResource* out_resource,
    viz::ReleaseCallback* out_release_callback) {
  if (disposed_) {
    return false;
  }

  if (!image_) {
    return false;
  }

  if (has_presented_since_last_set_image_) {
    return false;
  }

  has_presented_since_last_set_image_ = true;

  const bool gpu_compositing = SharedGpuContext::IsGpuCompositingEnabled();

  gpu::SyncToken sync_token;
  auto shared_image =
      gpu_compositing
          ? PrepareGpuSharedImage(sync_token, out_release_callback)
          : PrepareSoftwareSharedImage(sync_token, out_release_callback);
  if (!shared_image) {
    return false;
  }

  *out_resource = viz::TransferableResource::Make(
      shared_image,
      viz::TransferableResource::ResourceSource::kImageLayerBridge, sync_token);
  return true;
}

scoped_refptr<gpu::ClientSharedImage>
ImageBitmapRenderingContext::PrepareGpuSharedImage(
    gpu::SyncToken& sync_token,
    viz::ReleaseCallback* out_release_callback) {
  scoped_refptr<StaticBitmapImage> image_for_compositor =
      ImageBitmapRenderingContext::MakeAccelerated(
          image_, SharedGpuContext::ContextProviderWrapper());
  if (!image_for_compositor) {
    return nullptr;
  }

  auto shared_image = image_for_compositor->GetSharedImage();
  if (!shared_image) {
    return nullptr;
  }

  sync_token = image_for_compositor->GetSyncToken();
  *out_release_callback = blink::BindOnce(
      &ImageBitmapRenderingContext::ResourceReleasedGpu,
      WrapWeakPersistent(this), std::move(image_for_compositor));
  return shared_image;
}

void ImageBitmapRenderingContext::ResourceReleasedGpu(
    scoped_refptr<StaticBitmapImage> image,
    const gpu::SyncToken& token,
    bool lost_resource) {
  CHECK(image);
  DCHECK(image->IsTextureBacked());
  if (token.HasData()) {
    image->UpdateSyncToken(token);
  }
}

ImageBitmapRenderingContext::SoftwareResource::SoftwareResource() = default;
ImageBitmapRenderingContext::SoftwareResource::SoftwareResource(
    SoftwareResource&& other) = default;
ImageBitmapRenderingContext::SoftwareResource&
ImageBitmapRenderingContext::SoftwareResource::operator=(
    SoftwareResource&& other) = default;

ImageBitmapRenderingContext::SoftwareResource
ImageBitmapRenderingContext::CreateOrRecycleSoftwareResource(
    const gfx::Size& size,
    const gfx::ColorSpace& color_space) {
  // Must call SharedImageInterfaceProvider() first so all base::WeakPtr
  // restored in |resource.sii_provider| is updated.
  auto* sii_provider = SharedGpuContext::SharedImageInterfaceProvider();
  DCHECK(sii_provider);
  auto it = std::remove_if(
      recycled_software_resources_.begin(), recycled_software_resources_.end(),
      [&size, &color_space](const SoftwareResource& resource) {
        return resource.shared_image->size() != size ||
               resource.shared_image->color_space() != color_space ||
               !resource.sii_provider;
      });

  recycled_software_resources_.Shrink(
      static_cast<wtf_size_t>(it - recycled_software_resources_.begin()));

  if (!recycled_software_resources_.empty()) {
    SoftwareResource resource = std::move(recycled_software_resources_.back());
    recycled_software_resources_.pop_back();
    return resource;
  }

  // There are no resources to recycle so allocate a new one.
  SoftwareResource resource;
  auto* shared_image_interface = sii_provider->SharedImageInterface();
  if (!shared_image_interface) {
    return resource;
  }
  resource.shared_image =
      shared_image_interface->CreateSharedImageForSoftwareCompositor(
          {viz::SinglePlaneFormat::kBGRA_8888, size, color_space,
           gpu::SHARED_IMAGE_USAGE_CPU_WRITE_ONLY, "ImageLayerBridgeBitmap"});

  resource.sii_provider = sii_provider->GetWeakPtr();
  resource.sync_token = resource.shared_image->creation_sync_token();
  shared_image_interface->VerifySyncToken(resource.sync_token);

  return resource;
}

scoped_refptr<gpu::ClientSharedImage>
ImageBitmapRenderingContext::PrepareSoftwareSharedImage(
    gpu::SyncToken& sync_token,
    viz::ReleaseCallback* out_release_callback) {
  image_ = image_->MakeUnaccelerated();
  if (!image_) {
    return nullptr;
  }

  const PaintImage paint_image = image_->PaintImageForCurrentFrame();
  if (!paint_image) {
    return nullptr;
  }

  const gfx::Size target_size = image_->PreferredDisplaySize();

  SoftwareResource resource =
      CreateOrRecycleSoftwareResource(target_size, image_->GetColorSpace());
  if (!resource.shared_image) {
    return nullptr;
  }

  SkImageInfo dst_info = SkImageInfo::Make(
      target_size.width(), target_size.height(),
      ToClosestSkColorType(resource.shared_image->format()),
      kPremul_SkAlphaType, paint_image.GetSkImageInfo().refColorSpace());

  // Copy pixels into SharedMemory owned by `resource`.
  auto dst_mapping = resource.shared_image->Map();
  if (!dst_mapping) {
    // Mapping shared memory can fail under memory pressure or lost channel.
    return nullptr;
  }
  const SkPixmap dst_pixmap = dst_mapping->GetSkPixmapForPlane(0, dst_info);
  if (!image_->ReadPixelsWithOrientation(dst_pixmap)) {
    return nullptr;
  }

  auto shared_image = resource.shared_image;
  sync_token = resource.sync_token;
  *out_release_callback =
      blink::BindOnce(&ImageBitmapRenderingContext::ResourceReleasedSoftware,
                      WrapWeakPersistent(this), std::move(resource));
  return shared_image;
}

void ImageBitmapRenderingContext::ResourceReleasedSoftware(
    SoftwareResource resource,
    const gpu::SyncToken& sync_token,
    bool lost_resource) {
  if (!disposed_ && !lost_resource) {
    recycled_software_resources_.push_back(std::move(resource));
  }
}

bool ImageBitmapRenderingContext::IsPaintable() const {
  return !!image_;
}

void ImageBitmapRenderingContext::Trace(Visitor* visitor) const {
  ScriptWrappable::Trace(visitor);
  CanvasRenderingContext::Trace(visitor);
}

scoped_refptr<ExportedCanvasResource>
ImageBitmapRenderingContext::GetResourceForPushFrame(
    bool& should_call_push_frame) {
  should_call_push_frame = false;
  CHECK(Host()->IsOffscreenCanvas());
  if (isContextLost() && !IsContextBeingRestored()) {
    return nullptr;
  }

  scoped_refptr<StaticBitmapImage> image = image_;
  if (!image) {
    return nullptr;
  }

  const gfx::Size target_size = image->PreferredDisplaySize();

  // If the size of the cached provider doesn't match that of the current image
  // (e.g. because it was created for a previous image of a different size),
  // drop it to ensure that it is recreated with the correct size below.
  if (resource_provider_for_offscreen_canvas_ &&
      resource_provider_for_offscreen_canvas_->Size() != target_size) {
    resource_provider_for_offscreen_canvas_.reset();
  }

  if (resource_provider_for_offscreen_canvas_) {
    if (!resource_provider_for_offscreen_canvas_->IsValid()) {
      // The canvas context is not lost but the provider is invalid. This
      // happens if the GPU process dies in the middle of a render task. The
      // canvas is notified of GPU context losses via the `NotifyGpuContextLost`
      // callback and restoration happens in `TryRestoreContextEvent`. Both
      // callbacks are executed in their own separate task. If the GPU context
      // goes invalid in the middle of a render task, the canvas won't
      // immediately know about it and canvas APIs will continue using the
      // provider that is now invalid. We can early return here, trying to
      // re-create the provider right away would just fail. We need to let
      // `TryRestoreContextEvent` wait for the GPU process to up again.
      return nullptr;
    }
  } else {
    if (!Host()->IsValidImageSize() && !Host()->Size().IsEmpty()) {
      LoseContext(CanvasRenderingContext::kInvalidCanvasSize);
      return nullptr;
    }

    const bool is_gpu_compositing_enabled =
        SharedGpuContext::IsGpuCompositingEnabled();

    // TODO(https://crbug.com/40206688): These values should reflect the
    // ImageBitmap.
    const SkAlphaType alpha_type = kPremul_SkAlphaType;
    const viz::SharedImageFormat format = GetN32FormatForCanvas();
    const gfx::ColorSpace color_space = gfx::ColorSpace::CreateSRGB();
    const gfx::HDRMetadata hdr_metadata;
    if (is_gpu_compositing_enabled) {
      resource_provider_for_offscreen_canvas_ =
          CanvasNon2DResourceProvider::Create(
              target_size, format, alpha_type, color_space, hdr_metadata,
              gpu::SHARED_IMAGE_USAGE_DISPLAY_READ,
              blink::BindOnce(&CanvasRenderingContextHost::NotifyGpuContextLost,
                              WrapWeakPersistent(Host())));
    } else if (static_cast<OffscreenCanvas*>(Host())->HasPlaceholderCanvas()) {
      resource_provider_for_offscreen_canvas_ =
          CanvasNon2DResourceProvider::CreateForSoftwareCompositor(
              target_size, format, alpha_type, color_space, hdr_metadata,
              SharedGpuContext::SharedImageInterfaceProvider(),
              blink::BindOnce(&CanvasRenderingContextHost::NotifyGpuContextLost,
                              WrapWeakPersistent(Host())));
    }

    Host()->UpdateMemoryUsage();

    if (resource_provider_for_offscreen_canvas_.get()) {
      Host()->DidDraw();
    }
  }

  if (!resource_provider_for_offscreen_canvas_) {
    return nullptr;
  }

  scoped_refptr<ExportedCanvasResource> resource =
      resource_provider_for_offscreen_canvas_
          ->DoExternalOverdrawAndProduceResource([&](cc::PaintCanvas& canvas) {
            DrawImageWithOrientation(canvas, *image, target_size,
                                     /*preserve_hdr_values=*/false);
          });
  should_call_push_frame = true;
  return resource;
}

V8RenderingContext* ImageBitmapRenderingContext::AsV8RenderingContext() {
  return MakeGarbageCollected<V8RenderingContext>(this);
}

V8OffscreenRenderingContext*
ImageBitmapRenderingContext::AsV8OffscreenRenderingContext() {
  return MakeGarbageCollected<V8OffscreenRenderingContext>(this);
}

void ImageBitmapRenderingContext::transferFromImageBitmap(
    ImageBitmap* image_bitmap,
    ExceptionState& exception_state) {
  if (image_bitmap && image_bitmap->IsNeutered()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidStateError,
        "The input ImageBitmap has been detached");
    return;
  }

  if (image_bitmap && image_bitmap->WouldTaintOrigin()) {
    Host()->SetOriginTainted();
  }

  SetImage(image_bitmap);
}

ImageBitmap* ImageBitmapRenderingContext::TransferToImageBitmap(
    ScriptState*,
    ExceptionState&) {
  scoped_refptr<StaticBitmapImage> image = GetImageAndResetInternal();
  if (!image)
    return nullptr;

  image->SetOriginClean(Host()->OriginClean());
  image->Transfer();
  return MakeGarbageCollected<ImageBitmap>(std::move(image));
}

void ImageBitmapRenderingContext::Reshape(gfx::Size old_size,
                                          gfx::Size new_size) {
  if (Host()->IsOffscreenCanvas()) {
    if (old_size != new_size) {
      resource_provider_for_offscreen_canvas_.reset();
      Host()->DiscardResources();
      DidDraw(CanvasPerformanceMonitor::DrawType::kOther);
    }
  } else {
    Host()->UpdateMemoryUsage();
  }
}

CanvasRenderingContext* ImageBitmapRenderingContext::Factory::Create(
    ExecutionContext*,
    CanvasRenderingContextHost* host,
    const CanvasContextCreationAttributesCore& attrs) {
  CanvasRenderingContext* rendering_context =
      MakeGarbageCollected<ImageBitmapRenderingContext>(host, attrs);
  DCHECK(rendering_context);
  return rendering_context;
}

}  // namespace blink
