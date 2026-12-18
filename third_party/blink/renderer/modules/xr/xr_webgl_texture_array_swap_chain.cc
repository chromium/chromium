// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/xr/xr_webgl_texture_array_swap_chain.h"

#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/blink/renderer/modules/webgl/webgl_framebuffer.h"
#include "third_party/blink/renderer/modules/webgl/webgl_rendering_context_base.h"
#include "third_party/blink/renderer/modules/webgl/webgl_texture.h"

namespace blink {

namespace {

XRWebGLSwapChain::Descriptor MakeLayerDescriptor(
    XRWebGLSwapChain* wrapped_swap_chain,
    uint32_t layers,
    bool clear_on_access) {
  // Copy the wrapped swap chain's descriptor and divide its width by the
  // number of requested layers.
  XRWebGLSwapChain::Descriptor descriptor = wrapped_swap_chain->descriptor();

  CHECK_EQ(descriptor.width % layers, 0ul);
  descriptor.width /= layers;
  descriptor.layers = layers;
  descriptor.is_texture_array = true;
  descriptor.clear_on_access = clear_on_access;
  return descriptor;
}

}  // namespace

XRWebGLTextureArraySwapChain::XRWebGLTextureArraySwapChain(
    XRWebGLSwapChain* wrapped_swap_chain,
    uint32_t layers,
    bool clear_on_access)
    : XRWebGLSwapChain(
          wrapped_swap_chain->context(),
          MakeLayerDescriptor(wrapped_swap_chain, layers, clear_on_access),
          wrapped_swap_chain->webgl2()),
      wrapped_swap_chain_(wrapped_swap_chain) {
  CHECK(wrapped_swap_chain_);
  CHECK(webgl2());  // Texture arrays are only available in WebGL 2
}

void XRWebGLTextureArraySwapChain::OnContextGenerationChanged() {
  owned_texture_ = 0;
  copy_program_ = 0;
  texture_uniform_ = -1;
  layer_count_uniform_ = -1;
  vao_ = 0;
  wrapped_swap_chain_->SyncContextGeneration();
}

void XRWebGLTextureArraySwapChain::Dispose() {
  if (!IsContextGenerationValid()) {
    SyncContextGeneration();
    return;
  }
  InvalidateCurrentTexture();

  gpu::gles2::GLES2Interface* gl = context()->ContextGL();
  if (!gl) {
    return;
  }

  if (vao_) {
    gl->DeleteVertexArraysOES(1, &vao_);
    vao_ = 0;
  }

  if (owned_texture_) {
    gl->DeleteTextures(1, &owned_texture_);
    owned_texture_ = 0;
  }

  if (copy_program_) {
    gl->DeleteProgram(copy_program_);
    copy_program_ = 0;
  }
}

WebGLUnownedTexture* XRWebGLTextureArraySwapChain::ProduceTexture() {
  gpu::gles2::GLES2Interface* gl = context()->ContextGL();
  if (!gl) {
    return nullptr;
  }

  GLuint texture = 0;
  gl->GenTextures(1, &texture);
  if (!texture) {
    return nullptr;
  }
  gl->BindTexture(GL_TEXTURE_2D_ARRAY, texture);
  gl->TexStorage3D(GL_TEXTURE_2D_ARRAY, 1, descriptor().internal_format,
                   descriptor().width, descriptor().height,
                   descriptor().layers);
  gl->TexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  gl->TexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

  // WebGLRenderingContextBase inherits from DrawingBuffer::Client, but makes
  // all the methods private. Downcasting allows us to access them.
  DrawingBuffer::Client* client =
      static_cast<DrawingBuffer::Client*>(context());
  client->DrawingBufferClientRestoreTexture2DArrayBinding();

  owned_texture_ = texture;
  return MakeGarbageCollected<WebGLUnownedTexture>(context(), owned_texture_,
                                                   GL_TEXTURE_2D_ARRAY);
}

void XRWebGLTextureArraySwapChain::SetLayer(XRCompositionLayer* layer) {
  XRWebGLSwapChain::SetLayer(layer);
  wrapped_swap_chain_->SetLayer(layer);
}

void XRWebGLTextureArraySwapChain::OnFrameStart() {
  XRWebGLSwapChain::OnFrameStart();
  wrapped_swap_chain_->OnFrameStart();
}

void XRWebGLTextureArraySwapChain::OnFrameEnd() {
  SyncContextGeneration();
  absl::Cleanup end_wrapped_frame = [this] {
    wrapped_swap_chain_->OnFrameEnd();
  };
  if (!texture_was_queried()) {
    return;
  }

  gpu::gles2::GLES2Interface* gl = context()->ContextGL();
  WebGLFramebuffer* framebuffer = gl ? GetFramebuffer() : nullptr;
  if (!framebuffer) {
    ResetTextureQueried();
    return;
  }

  // Copy from the layers texture to the side-by-side wrapped texture.
  // Note: This could be done with less state-shifting but a bug on Qualcomm
  // devices prevents copying from non-zero layers of an array textures.
  // See crbug.com/391919452
  WebGLUnownedTexture* source_texture = GetCurrentTexture();
  GLuint copy_program = GetCopyProgram();
  if (!source_texture || !source_texture->Validate(context()) ||
      !source_texture->HasObject() || !copy_program || texture_uniform_ < 0 ||
      layer_count_uniform_ < 0) {
    ResetTextureQueried();
    return;
  }

  // Generate an internal VAO if one hasn't been already to more easily handle
  // the default vertex state needed for this copy.
  if (!vao_) {
    gl->GenVertexArraysOES(1, &vao_);
    if (!vao_) {
      ResetTextureQueried();
      return;
    }
  }

  WebGLUnownedTexture* wrapped_texture =
      wrapped_swap_chain_->GetCurrentTexture();
  if (!wrapped_texture || !wrapped_texture->Validate(context()) ||
      !wrapped_texture->HasObject()) {
    ResetTextureQueried();
    return;
  }

  {
    ScopedXRWebGLStateRestorer restorer(context(), GL_TEXTURE_2D_ARRAY);

    gl->BindFramebuffer(GL_FRAMEBUFFER, framebuffer->Object());
    gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                             GL_TEXTURE_2D, wrapped_texture->Object(), 0);

    gl->Viewport(0, 0, wrapped_swap_chain_->descriptor().width,
                 wrapped_swap_chain_->descriptor().height);

    gl->BindVertexArrayOES(vao_);

    gl->UseProgram(copy_program);
    gl->Uniform1i(texture_uniform_, 0);
    gl->Uniform1f(layer_count_uniform_, descriptor().layers);

    gl->ActiveTexture(GL_TEXTURE0);
    gl->BindTexture(GL_TEXTURE_2D_ARRAY, source_texture->Object());

    // Draw one quad for each layer.
    gl->DrawArraysInstancedANGLE(GL_TRIANGLES, 0, 6, descriptor().layers);

    gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                             GL_TEXTURE_2D, 0, 0);
  }

  // Intentionally not calling ResetCurrentTexture() here to keep the previously
  // produced texture for the next frame.
}

// Gets a program that does a copy from a TEXTURE_2D_ARRAY to a side-by-side
// framebuffer. The copy is done with a single instanced draw call, with each
// instance blitting a different layer to an offset position in the framebuffer.
GLuint XRWebGLTextureArraySwapChain::GetCopyProgram() {
  // Check to see if we already have a copy program, and if not create one.
  if (!copy_program_) {
    gpu::gles2::GLES2Interface* gl = context()->ContextGL();
    if (!gl) {
      return 0;
    }

    // Internal shader used to copy between two textures
    GLuint program = gl->CreateProgram();
    if (!program) {
      return 0;
    }
    std::string vert_source = R"(#version 300 es
      out vec3 v_texcoord;
      uniform float u_layer_count;

      void main() {
          const vec2 quad[6] = vec2[6]
          (
              vec2(0.0f, 0.0f),
              vec2(0.0f, 1.0f),
              vec2(1.0f, 0.0f),

              vec2(0.0f, 1.0f),
              vec2(1.0f, 0.0f),
              vec2(1.0f, 1.0f)
          );

          vec2 pos = quad[gl_VertexID] + vec2(float(gl_InstanceID), 0.0f);
          pos /= vec2(u_layer_count, 1.0f);
          gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
          v_texcoord = vec3(quad[gl_VertexID], float(gl_InstanceID));
      }
    )";

    const GLchar* vert_shader_data = vert_source.c_str();
    const GLint vert_shader_length = static_cast<GLint>(vert_source.length());

    GLuint vs = gl->CreateShader(GL_VERTEX_SHADER);
    if (!vs) {
      gl->DeleteProgram(program);
      return 0;
    }
    gl->ShaderSource(vs, 1, &vert_shader_data, &vert_shader_length);
    gl->CompileShader(vs);
    gl->AttachShader(program, vs);
    gl->DeleteShader(vs);

    std::string frag_source = R"(#version 300 es
      precision highp float;
      precision highp sampler2DArray;
      uniform sampler2DArray u_source_texture;

      in vec3 v_texcoord;
      out vec4 output_color;

      void main() {
        output_color = texture(u_source_texture, v_texcoord);
      }
    )";

    const GLchar* frag_shader_data = frag_source.c_str();
    const GLint frag_shader_length = static_cast<GLint>(frag_source.length());

    GLuint fs = gl->CreateShader(GL_FRAGMENT_SHADER);
    if (!fs) {
      gl->DeleteProgram(program);
      return 0;
    }
    gl->ShaderSource(fs, 1, &frag_shader_data, &frag_shader_length);
    gl->CompileShader(fs);
    gl->AttachShader(program, fs);
    gl->DeleteShader(fs);

    gl->LinkProgram(program);
    GLint link_status = 0;
    gl->GetProgramiv(program, GL_LINK_STATUS, &link_status);
    if (link_status == GL_FALSE) {
      gl->DeleteProgram(program);
      return 0;
    }
    GLint texture_uniform = gl->GetUniformLocation(program, "u_source_texture");
    GLint layer_count_uniform =
        gl->GetUniformLocation(program, "u_layer_count");
    if (texture_uniform == -1 || layer_count_uniform == -1) {
      gl->DeleteProgram(program);
      return 0;
    }
    copy_program_ = program;
    texture_uniform_ = texture_uniform;
    layer_count_uniform_ = layer_count_uniform;
  }

  return copy_program_;
}

std::unique_ptr<SharedImageHolder>
XRWebGLTextureArraySwapChain::TransferToSharedImageHolder() {
  SyncContextGeneration();
  return wrapped_swap_chain_->TransferToSharedImageHolder();
}

std::unique_ptr<SharedImageHolder>
XRWebGLTextureArraySwapChain::DoneWithSharedBuffer() {
  SyncContextGeneration();
  return wrapped_swap_chain_->DoneWithSharedBuffer();
}

gpu::SyncToken XRWebGLTextureArraySwapChain::GetSyncToken() const {
  return wrapped_swap_chain_->GetSyncToken();
}

void XRWebGLTextureArraySwapChain::Trace(Visitor* visitor) const {
  visitor->Trace(wrapped_swap_chain_);
  XRWebGLSwapChain::Trace(visitor);
}

}  // namespace blink
