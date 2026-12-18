// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/xr/xr_webgl_swap_chain.h"

#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/notreached.h"
#include "gpu/command_buffer/client/gles2_interface.h"
#include "third_party/blink/renderer/modules/webgl/webgl_framebuffer.h"
#include "third_party/blink/renderer/modules/webgl/webgl_rendering_context_base.h"
#include "third_party/blink/renderer/modules/webgl/webgl_texture.h"
#include "third_party/blink/renderer/modules/xr/xr_layer_shared_image_manager.h"
#include "third_party/blink/renderer/platform/graphics/gpu/drawing_buffer.h"
#include "third_party/blink/renderer/platform/graphics/gpu/xr_webgl_drawing_buffer.h"

namespace blink {

ScopedXRWebGLStateRestorer::ScopedXRWebGLStateRestorer(
    WebGLRenderingContextBase* context,
    GLenum source_texture_target)
    : context_(context),
      gl_(context->ContextGL()),
      source_texture_target_(source_texture_target) {
  if (!gl_) {
    return;
  }

  gl_->GetIntegerv(GL_VIEWPORT, viewport_.data());

  depth_test_enabled_ = gl_->IsEnabled(GL_DEPTH_TEST);
  stencil_test_enabled_ = gl_->IsEnabled(GL_STENCIL_TEST);
  culling_enabled_ = gl_->IsEnabled(GL_CULL_FACE);
  blend_enabled_ = gl_->IsEnabled(GL_BLEND);
  dither_enabled_ = gl_->IsEnabled(GL_DITHER);

  polygon_mode_extension_enabled_ =
      context_->ExtensionsUtil()->IsExtensionEnabled("WEBGL_polygon_mode");
  if (polygon_mode_extension_enabled_) {
    GLint value = 0;
    gl_->GetIntegerv(GL_POLYGON_MODE_ANGLE, &value);
    polygon_mode_ = static_cast<GLenum>(value);
    gl_->PolygonModeANGLE(GL_FRONT_AND_BACK, GL_FILL_ANGLE);
  }

  gl_->Disable(GL_DEPTH_TEST);
  gl_->Disable(GL_STENCIL_TEST);
  gl_->Disable(GL_CULL_FACE);
  gl_->Disable(GL_BLEND);
  gl_->Disable(GL_DITHER);
  gl_->Disable(GL_SCISSOR_TEST);

  if (context_->IsWebGL2()) {
    gl_->Disable(GL_RASTERIZER_DISCARD);
  }

  gl_->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  gl_->DepthMask(GL_FALSE);
}

ScopedXRWebGLStateRestorer::~ScopedXRWebGLStateRestorer() {
  if (!gl_) {
    return;
  }

  gl_->Viewport(viewport_[0], viewport_[1], viewport_[2], viewport_[3]);

  if (depth_test_enabled_) {
    gl_->Enable(GL_DEPTH_TEST);
  }
  if (stencil_test_enabled_) {
    gl_->Enable(GL_STENCIL_TEST);
  }
  if (culling_enabled_) {
    gl_->Enable(GL_CULL_FACE);
  }
  if (blend_enabled_) {
    gl_->Enable(GL_BLEND);
  }
  if (dither_enabled_) {
    gl_->Enable(GL_DITHER);
  }

  if (polygon_mode_extension_enabled_ && polygon_mode_ != GL_FILL_ANGLE) {
    gl_->PolygonModeANGLE(GL_FRONT_AND_BACK, polygon_mode_);
  }

  DrawingBuffer::Client* client = static_cast<DrawingBuffer::Client*>(context_);

  switch (source_texture_target_) {
    case GL_TEXTURE_2D:
      client->DrawingBufferClientRestoreTexture2DBinding();
      break;
    case GL_TEXTURE_2D_ARRAY:
      client->DrawingBufferClientRestoreTexture2DArrayBinding();
      break;
    case GL_TEXTURE_CUBE_MAP:
      client->DrawingBufferClientRestoreTextureCubeMapBinding();
      break;
    default:
      NOTREACHED();
  }

  client->DrawingBufferClientRestoreScissorTest();
  client->DrawingBufferClientRestoreRasterizerDiscard();
  client->DrawingBufferClientRestoreMaskAndClearValues();
  client->DrawingBufferClientRestoreFramebufferBinding();

  context_->RestoreArrayBinding();
  context_->RestoreVertexArrayObjectBinding();
  context_->RestoreProgram();
  context_->RestoreActiveTexture();
}

XRWebGLSwapChain::XRWebGLSwapChain(
    WebGLRenderingContextBase* context,
    const XRWebGLSwapChain::Descriptor& descriptor,
    bool webgl2)
    : webgl_context_(context),
      context_generation_(context ? context->GetContextGeneration() : 0),
      descriptor_(descriptor),
      webgl2_(webgl2) {
  CHECK(context);
}

void XRWebGLSwapChain::OnFrameStart() {
  XRSwapChain::OnFrameStart();
  SyncContextGeneration();
}

void XRWebGLSwapChain::OnBeforeGetCurrentTexture() {
  SyncContextGeneration();
}

void XRWebGLSwapChain::SyncContextGeneration() {
  if (IsContextGenerationValid()) {
    return;
  }
  context_generation_ = webgl_context_->GetContextGeneration();
  ResetTextureQueried();
  InvalidateCurrentTexture();
  framebuffer_ = nullptr;
  OnContextGenerationChanged();
}

bool XRWebGLSwapChain::IsContextGenerationValid() const {
  return webgl_context_->GetContextGeneration() == context_generation_;
}

void XRWebGLSwapChain::InvalidateCurrentTexture() {
  if (WebGLUnownedTexture* texture = ResetCurrentTexture()) {
    if (texture->HasObject()) {
      texture->OnGLDeleteTextures();
    }
  }
}

void XRWebGLSwapChain::OnTextureQueried() {
  DLOG(ERROR) << __func__
              << " clear_on_access=" << descriptor().clear_on_access;
  if (descriptor().clear_on_access) {
    ClearCurrentTexture();
  }
}

// Clears the contents of the current texture to transparent black or 0 (for
// depth/stencil textures).
void XRWebGLSwapChain::ClearCurrentTexture() {
  DLOG(ERROR) << __func__;
  SyncContextGeneration();
  WebGLUnownedTexture* texture = current_texture();
  if (!texture || !texture->Validate(context()) || !texture->HasObject()) {
    DLOG(ERROR) << __func__ << " No texture";
    return;
  }

  gpu::gles2::GLES2Interface* gl = context()->ContextGL();
  if (!gl) {
    DLOG(ERROR) << __func__ << " NO Gl";
    return;
  }

  WebGLFramebuffer* framebuffer = GetFramebuffer();
  if (!framebuffer) {
    return;
  }

  GLenum attachment = descriptor_.attachment_target;
  gl->BindFramebuffer(GL_FRAMEBUFFER, framebuffer->Object());

  GLbitfield clear_bits = 0;
  if (attachment == GL_COLOR_ATTACHMENT0) {
    DLOG(ERROR) << __func__ << " Performing color clear";
    clear_bits |= GL_COLOR_BUFFER_BIT;
    gl->ColorMask(true, true, true, true);
    gl->ClearColor(0, 0, 0, 0);
  } else if (attachment == GL_DEPTH_ATTACHMENT) {
    DLOG(ERROR) << __func__ << " Performing depth clear";
    clear_bits |= GL_DEPTH_BUFFER_BIT;
    gl->DepthMask(true);
    gl->ClearDepthf(1.0f);
  } else if (attachment == GL_STENCIL_ATTACHMENT) {
    DLOG(ERROR) << __func__ << " Performing stencil clear";
    clear_bits |= GL_STENCIL_BUFFER_BIT;
    gl->StencilMaskSeparate(GL_FRONT, true);
    gl->ClearStencil(0);
  } else {
    DLOG(ERROR) << __func__ << " Unknown Attachment, not setting clear bits";
  }

  gl->Disable(GL_SCISSOR_TEST);
  if (webgl2_) {
    gl->Disable(GL_RASTERIZER_DISCARD);
  }

  switch (texture->GetTarget()) {
    case GL_TEXTURE_2D_ARRAY: {
      DLOG(ERROR) << __func__ << " Performing texture array clear";
      const uint32_t layer_count = GetClearLayerCount();
      for (uint32_t i = 0; i < layer_count; ++i) {
        gl->FramebufferTextureLayer(GL_FRAMEBUFFER, attachment,
                                    texture->Object(), 0, i);
        gl->Clear(clear_bits);
      }
      if (ShouldDetachAfterClear()) {
        gl->FramebufferTextureLayer(GL_FRAMEBUFFER, attachment, 0, 0, 0);
      }
      break;
    }
    case GL_TEXTURE_CUBE_MAP:
      DLOG(ERROR) << __func__ << " Performing cube clear";
      for (uint32_t i = 0; i < 6; ++i) {
        gl->FramebufferTexture2D(GL_FRAMEBUFFER, attachment,
                                 GL_TEXTURE_CUBE_MAP_POSITIVE_X + i,
                                 texture->Object(), 0);
        gl->Clear(clear_bits);
      }
      if (ShouldDetachAfterClear()) {
        gl->FramebufferTexture2D(GL_FRAMEBUFFER, attachment,
                                 GL_TEXTURE_CUBE_MAP_POSITIVE_X, 0, 0);
      }
      break;
    case GL_TEXTURE_2D:
      DLOG(ERROR) << __func__ << " Performing default clear";
      gl->FramebufferTexture2D(GL_FRAMEBUFFER, attachment, GL_TEXTURE_2D,
                               texture->Object(), 0);
      gl->Clear(clear_bits);
      if (ShouldDetachAfterClear()) {
        gl->FramebufferTexture2D(GL_FRAMEBUFFER, attachment, GL_TEXTURE_2D, 0,
                                 0);
      }
      break;
    default:
      // No other textures types are supported.
      NOTREACHED();
  }
  gl->Flush();

  // WebGLRenderingContextBase inherits from DrawingBuffer::Client, but makes
  // all the methods private. Downcasting allows us to access them.
  DrawingBuffer::Client* client =
      static_cast<DrawingBuffer::Client*>(context());

  client->DrawingBufferClientRestoreScissorTest();
  client->DrawingBufferClientRestoreRasterizerDiscard();
  client->DrawingBufferClientRestoreMaskAndClearValues();
  client->DrawingBufferClientRestoreFramebufferBinding();
}

WebGLFramebuffer* XRWebGLSwapChain::GetFramebuffer() {
  SyncContextGeneration();
  if (webgl_context_->isContextLost() || !webgl_context_->ContextGL()) {
    framebuffer_ = nullptr;
    return nullptr;
  }
  if (!framebuffer_ || !framebuffer_->Validate(webgl_context_) ||
      !framebuffer_->HasObject()) {
    framebuffer_ = webgl_context_->createFramebuffer();
  }
  if (!framebuffer_ || !framebuffer_->Validate(webgl_context_) ||
      !framebuffer_->HasObject()) {
    framebuffer_ = nullptr;
    return nullptr;
  }
  return framebuffer_.Get();
}

uint32_t XRWebGLSwapChain::GetClearLayerCount() const {
  return descriptor_.layers;
}

void XRWebGLSwapChain::Trace(Visitor* visitor) const {
  visitor->Trace(webgl_context_);
  visitor->Trace(framebuffer_);
  XRSwapChain::Trace(visitor);
}

XRWebGLStaticSwapChain::XRWebGLStaticSwapChain(
    WebGLRenderingContextBase* context,
    const XRWebGLSwapChain::Descriptor& descriptor,
    bool webgl2)
    : XRWebGLSwapChain(context, descriptor, webgl2) {}

void XRWebGLStaticSwapChain::OnContextGenerationChanged() {
  owned_texture_ = 0;
}

void XRWebGLStaticSwapChain::Dispose() {
  if (!IsContextGenerationValid()) {
    SyncContextGeneration();
    return;
  }
  InvalidateCurrentTexture();
  if (owned_texture_) {
    gpu::gles2::GLES2Interface* gl = context()->ContextGL();
    if (!gl) {
      return;
    }

    gl->DeleteTextures(1, &owned_texture_);
    owned_texture_ = 0;
  }
}

WebGLUnownedTexture* XRWebGLStaticSwapChain::ProduceTexture() {
  gpu::gles2::GLES2Interface* gl = context()->ContextGL();
  if (!gl) {
    return nullptr;
  }

  GLenum target =
      descriptor().is_texture_array ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D;
  GLuint texture = 0;
  gl->GenTextures(1, &texture);
  if (!texture) {
    return nullptr;
  }
  gl->BindTexture(target, texture);

  // WebGLRenderingContextBase inherits from DrawingBuffer::Client, but makes
  // all the methods private. Downcasting allows us to access them.
  DrawingBuffer::Client* client =
      static_cast<DrawingBuffer::Client*>(context());

  if (target == GL_TEXTURE_2D_ARRAY) {
    CHECK(webgl2());  // Texture arrays are only available in WebGL 2
    gl->TexStorage3D(target, 1, descriptor().internal_format,
                     descriptor().width, descriptor().height,
                     descriptor().layers);

    client->DrawingBufferClientRestoreTexture2DArrayBinding();
  } else {
    if (webgl2()) {
      gl->TexStorage2DEXT(target, 1, descriptor().internal_format,
                          descriptor().width, descriptor().height);
    } else {
      gl->TexImage2D(target, 0, descriptor().format, descriptor().width,
                     descriptor().height, 0, descriptor().format,
                     descriptor().type, nullptr);
    }

    client->DrawingBufferClientRestoreTexture2DBinding();
  }

  owned_texture_ = texture;
  return MakeGarbageCollected<WebGLUnownedTexture>(context(), owned_texture_,
                                                   target);
}

void XRWebGLStaticSwapChain::OnFrameEnd() {
  SyncContextGeneration();
  // Intentionally not calling ResetCurrentTexture() here to keep the previously
  // produced texture for the next frame.
}

XRWebGLSharedImageSwapChain::XRWebGLSharedImageSwapChain(
    WebGLRenderingContextBase* context,
    const XRWebGLSwapChain::Descriptor& descriptor,
    bool webgl2)
    : XRWebGLSwapChain(context, descriptor, webgl2) {}

XRWebGLSharedImageSwapChain::~XRWebGLSharedImageSwapChain() = default;

void XRWebGLSharedImageSwapChain::OnContextGenerationChanged() {
  EndTextureAccess(/*verify_sync_token=*/true);
  sync_token_.Clear();
}

void XRWebGLSharedImageSwapChain::Dispose() {
  if (!IsContextGenerationValid()) {
    SyncContextGeneration();
    return;
  }
  EndTextureAccess(/*verify_sync_token=*/false);
}

WebGLUnownedTexture* XRWebGLSharedImageSwapChain::ProduceTexture() {
  if (!context() || context()->isContextLost()) {
    return nullptr;
  }

  DrawingBuffer* drawing_buffer = context()->GetDrawingBuffer();
  if (!drawing_buffer || drawing_buffer->destroyed()) {
    return nullptr;
  }

  base::WeakPtr<WebGraphicsContext3DProviderWrapper> context_provider_wrapper =
      drawing_buffer->ContextProviderWeakPtr();
  if (!context_provider_wrapper) {
    return nullptr;
  }

  gpu::gles2::GLES2Interface* context_gl =
      context_provider_wrapper->ContextProvider().ContextGL();
  if (!context_gl) {
    return nullptr;
  }

  if (!layer()) {
    return nullptr;
  }

  const XRSharedImageData& content_image_data = layer()->SharedImage();
  if (!content_image_data.shared_image) {
    return nullptr;
  }

  if (descriptor().clear_on_access && !GetFramebuffer()) {
    return nullptr;
  }

  const GLenum texture_target =
      content_image_data.shared_image->GetTextureTarget();
  if ((texture_target != GL_TEXTURE_2D &&
       texture_target != GL_TEXTURE_2D_ARRAY) ||
      (texture_target == GL_TEXTURE_2D_ARRAY && !webgl2())) {
    return nullptr;
  }
  DCHECK_EQ(texture_target == GL_TEXTURE_2D_ARRAY,
            descriptor().is_texture_array);

  // Create a texture backed by the shared image.
  CHECK(!context_provider_wrapper_);
  CHECK(!shared_image_texture_);
  CHECK(!shared_image_scoped_access_);

  context_provider_wrapper_ = std::move(context_provider_wrapper);
  context_provider_wrapper_->AddObserver(this);
  scoped_shared_image_ = content_image_data.shared_image;

  shared_image_texture_ = scoped_shared_image_->CreateGLTexture(context_gl);
  shared_image_scoped_access_ =
      shared_image_texture_->BeginAccess(content_image_data.sync_token,
                                         /*readonly=*/false);
  shared_image_array_layers_ = content_image_data.shared_image->array_layers();

  return MakeGarbageCollected<WebGLUnownedTexture>(
      context(), shared_image_texture_->id(), texture_target);
}

void XRWebGLSharedImageSwapChain::EndTextureAccess(bool verify_sync_token) {
  shared_image_array_layers_ = 0;
  gpu::gles2::GLES2Interface* gl =
      context_provider_wrapper_
          ? context_provider_wrapper_->ContextProvider().ContextGL()
          : nullptr;
  const bool same_context = gl && context() && gl == context()->ContextGL();

  if (shared_image_scoped_access_) {
    if (gl && same_context && !verify_sync_token) {
      gl->Flush();
    }

    sync_token_ = gpu::SharedImageTexture::ScopedAccess::EndAccess(
        std::move(shared_image_scoped_access_));
    if (verify_sync_token && sync_token_.HasData() &&
        !sync_token_.verified_flush()) {
      if (gl) {
        int8_t* sync_token_data = sync_token_.GetData();
        gl->VerifySyncTokensCHROMIUM(&sync_token_data, 1);
      }
      if (!sync_token_.verified_flush()) {
        sync_token_.Clear();
      }
    }
  }

  if (shared_image_texture_) {
    shared_image_texture_.reset();
  }
  scoped_shared_image_.reset();

  if (context_provider_wrapper_) {
    context_provider_wrapper_->RemoveObserver(this);
    context_provider_wrapper_.reset();
  }

  InvalidateCurrentTexture();
}

void XRWebGLSharedImageSwapChain::OnFrameStart() {
  sync_token_.Clear();
  if (current_texture() || shared_image_texture_ ||
      shared_image_scoped_access_) {
    EndTextureAccess(/*verify_sync_token=*/false);
  }
  XRWebGLSwapChain::OnFrameStart();
}

void XRWebGLSharedImageSwapChain::OnContextDestroyed() {
  EndTextureAccess(/*verify_sync_token=*/true);
}

void XRWebGLSharedImageSwapChain::OnFrameEnd() {
  SyncContextGeneration();
  EndTextureAccess(/*verify_sync_token=*/false);
}

std::unique_ptr<SharedImageHolder>
XRWebGLSharedImageSwapChain::TransferToSharedImageHolder() {
  return DoneWithSharedBuffer();
}

std::unique_ptr<SharedImageHolder>
XRWebGLSharedImageSwapChain::DoneWithSharedBuffer() {
  if (!layer()) {
    return nullptr;
  }
  const XRSharedImageData& content_image_data = layer()->SharedImage();
  if (!content_image_data.shared_image) {
    return nullptr;
  }
  return std::make_unique<SharedImageHolder>(content_image_data.shared_image,
                                             sync_token_, base::DoNothing());
}

uint32_t XRWebGLSharedImageSwapChain::GetClearLayerCount() const {
  return shared_image_array_layers_;
}

}  // namespace blink
