// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/xr/xr_webgl_cubemap_swap_chain.h"

#include <vector>

#include "base/logging.h"
#include "third_party/blink/renderer/modules/webgl/webgl_framebuffer.h"
#include "third_party/blink/renderer/modules/webgl/webgl_rendering_context_base.h"
#include "third_party/blink/renderer/modules/webgl/webgl_texture.h"
#include "third_party/blink/renderer/modules/xr/xr_webgl_swap_chain.h"
#include "third_party/blink/renderer/platform/graphics/accelerated_static_bitmap_image.h"

namespace blink {

namespace {
constexpr GLushort kQuadIndices[] = {
    0, 1, 2,  // Triangle 1: bottom-left, bottom-right, top-left
    2, 1, 3   // Triangle 2: top-left, bottom-right, top-right
};
constexpr GLfloat kQuadVertices[] = {
    -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f, -0.5f,
};

constexpr char kVertexShader[] = R"(#version 100
  precision highp float;

  attribute vec2 a_Position;
  // Use a float uniform for better ES 2.0 compatibility
  uniform float u_FaceIndex;
  varying vec3 v_TexCoord3D;

  void main() {
    vec2 uv = a_Position * 2.0;

    // We use comparisons (< 0.5, < 1.5, etc.) to safely detect the integer value
    // stored in the float.
    if (u_FaceIndex < 0.5) { // Face 0 (+X)
      v_TexCoord3D = vec3(1.0, -uv.y, -uv.x);
    } else if (u_FaceIndex < 1.5) { // Face 1 (-X)
      v_TexCoord3D = vec3(-1.0, -uv.y, uv.x);
    } else if (u_FaceIndex < 2.5) { // Face 2 (+Y)
      v_TexCoord3D = vec3(uv.x, 1.0, uv.y);
    } else if (u_FaceIndex < 3.5) { // Face 3 (-Y)
      v_TexCoord3D = vec3(uv.x, -1.0, -uv.y);
    } else if (u_FaceIndex < 4.5) { // Face 4 (+Z)
      v_TexCoord3D = vec3(uv.x, -uv.y, 1.0);
    } else { // Face 5 (-Z)
      v_TexCoord3D = vec3(-uv.x, -uv.y, -1.0);
    }

    gl_Position = vec4(uv.x, uv.y, 0.0, 1.0);
  })";

constexpr char kFragmentShader[] = R"(#version 100
  precision highp float;
  varying vec3 v_TexCoord3D;
  uniform highp samplerCube u_Cubemap;

  void main() {
    gl_FragColor = textureCube(u_Cubemap, v_TexCoord3D);
  })";

bool VerifyShader(gpu::gles2::GLES2Interface* gl, GLuint shader_id) {
  GLint compile_status = 0;
  gl->GetShaderiv(shader_id, GL_COMPILE_STATUS, &compile_status);

  if (compile_status == GL_FALSE) {
    // Get the length of the error log
    GLint log_length = 0;
    gl->GetShaderiv(shader_id, GL_INFO_LOG_LENGTH, &log_length);

    // Allocate a buffer and retrieve the log
    std::vector<char> info_log(log_length);
    gl->GetShaderInfoLog(shader_id, log_length, nullptr, info_log.data());

    DLOG(ERROR) << "Shader compilation failed:\n" << info_log.data();
    return false;
  }
  return true;
}

bool VerifyProgram(gpu::gles2::GLES2Interface* gl, GLuint program_id) {
  GLint link_status = 0;
  gl->GetProgramiv(program_id, GL_LINK_STATUS, &link_status);

  if (link_status == GL_FALSE) {
    // Get the length of the error log
    GLint log_length = 0;
    gl->GetProgramiv(program_id, GL_INFO_LOG_LENGTH, &log_length);

    // Allocate a buffer and retrieve the log
    std::vector<char> info_log(log_length);
    gl->GetProgramInfoLog(program_id, log_length, nullptr, info_log.data());

    DLOG(ERROR) << "Program linking failed:\n" << info_log.data();
    return false;
  }
  return true;
}

bool AttachShader(gpu::gles2::GLES2Interface* gl,
                  GLuint program_id,
                  const char* shader_source,
                  GLenum shader_type) {
  const std::string_view source(shader_source);
  const GLchar* shader_data = source.data();
  const GLint shader_length = base::checked_cast<GLint>(source.length());

  GLuint shader = gl->CreateShader(shader_type);
  if (!shader) {
    return false;
  }
  gl->ShaderSource(shader, 1, &shader_data, &shader_length);
  gl->CompileShader(shader);
  if (!VerifyShader(gl, shader)) {
    gl->DeleteShader(shader);
    return false;
  }
  gl->AttachShader(program_id, shader);
  gl->DeleteShader(shader);
  return true;
}

XRWebGLSwapChain::Descriptor MakeLayerDescriptor(
    XRWebGLSwapChain* wrapped_swapchain,
    bool clear_on_access) {
  XRWebGLSwapChain::Descriptor descriptor = wrapped_swapchain->descriptor();
  descriptor.clear_on_access = clear_on_access;
  return descriptor;
}

}  // namespace

XRWebGLCubemapSwapChain::XRWebGLCubemapSwapChain(
    XRWebGLSwapChain* wrapped_swapchain,
    bool clear_on_access)
    : XRWebGLSwapChain(wrapped_swapchain->context(),
                       MakeLayerDescriptor(wrapped_swapchain, clear_on_access),
                       wrapped_swapchain->webgl2()),
      wrapped_swapchain_(wrapped_swapchain) {}

void XRWebGLCubemapSwapChain::OnContextGenerationChanged() {
  owned_texture_ = 0;
  vao_ = 0;
  vertex_buffer_ = 0;
  index_buffer_ = 0;
  copy_program_ = 0;
  texture_uniform_ = -1;
  face_index_uniform_ = -1;
  position_handle_ = -1;
  wrapped_swapchain_->SyncContextGeneration();
}

void XRWebGLCubemapSwapChain::Dispose() {
  if (!IsContextGenerationValid()) {
    return;
  }
  InvalidateCurrentTexture();
  gpu::gles2::GLES2Interface* gl = context()->ContextGL();
  if (!gl) {
    return;
  }
  if (owned_texture_) {
    gl->DeleteTextures(1, &owned_texture_);
    owned_texture_ = 0;
  }
  if (vao_) {
    gl->DeleteVertexArraysOES(1, &vao_);
    vao_ = 0;
  }
  if (vertex_buffer_) {
    gl->DeleteBuffers(1, &vertex_buffer_);
    vertex_buffer_ = 0;
  }
  if (index_buffer_) {
    gl->DeleteBuffers(1, &index_buffer_);
    index_buffer_ = 0;
  }
  if (copy_program_) {
    gl->DeleteProgram(copy_program_);
    copy_program_ = 0;
  }
}

WebGLUnownedTexture* XRWebGLCubemapSwapChain::ProduceTexture() {
  if (owned_texture_ && IsContextGenerationValid()) {
    return MakeGarbageCollected<WebGLUnownedTexture>(context(), owned_texture_,
                                                     GL_TEXTURE_CUBE_MAP);
  }

  gpu::gles2::GLES2Interface* gl = context()->ContextGL();
  if (!gl) {
    return nullptr;
  }

  ScopedXRWebGLStateRestorer restorer(context(), GL_TEXTURE_CUBE_MAP);

  GLuint cubemap_texture = 0;
  gl->GenTextures(1, &cubemap_texture);
  if (!cubemap_texture) {
    return nullptr;
  }
  gl->BindTexture(GL_TEXTURE_CUBE_MAP, cubemap_texture);
  gl->TexStorage2DEXT(GL_TEXTURE_CUBE_MAP, 1, descriptor().internal_format,
                      descriptor().width, descriptor().height);
  gl->TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  gl->TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

  // WebGLRenderingContextBase inherits from DrawingBuffer::Client, but makes
  // all the methods private. Downcasting allows us to access them.
  DrawingBuffer::Client* client =
      static_cast<DrawingBuffer::Client*>(context());
  client->DrawingBufferClientRestoreTextureCubeMapBinding();

  GLuint program = gl->CreateProgram();
  if (!program || !AttachShader(gl, program, kVertexShader, GL_VERTEX_SHADER) ||
      !AttachShader(gl, program, kFragmentShader, GL_FRAGMENT_SHADER)) {
    if (program) {
      gl->DeleteProgram(program);
    }
    gl->DeleteTextures(1, &cubemap_texture);
    return nullptr;
  }

  gl->LinkProgram(program);
  if (!VerifyProgram(gl, program)) {
    gl->DeleteProgram(program);
    gl->DeleteTextures(1, &cubemap_texture);
    return nullptr;
  }

  GLint position_handle = gl->GetAttribLocation(program, "a_Position");
  GLint face_index_uniform = gl->GetUniformLocation(program, "u_FaceIndex");
  GLint texture_uniform = gl->GetUniformLocation(program, "u_Cubemap");
  if (position_handle == -1 || face_index_uniform == -1 ||
      texture_uniform == -1) {
    gl->DeleteProgram(program);
    gl->DeleteTextures(1, &cubemap_texture);
    return nullptr;
  }

  // Generate an internal VAO to more easily handle the default vertex state
  // needed for this copy.
  GLuint vao = 0;
  gl->GenVertexArraysOES(1, &vao);
  gl->BindVertexArrayOES(vao);
  if (!vao) {
    gl->DeleteProgram(program);
    gl->DeleteTextures(1, &cubemap_texture);
    return nullptr;
  }

  GLuint vertex_buffer = 0;
  GLuint index_buffer = 0;
  gl->GenBuffers(1, &vertex_buffer);
  gl->GenBuffers(1, &index_buffer);
  if (!vertex_buffer || !index_buffer) {
    if (vertex_buffer) {
      gl->DeleteBuffers(1, &vertex_buffer);
    }
    if (index_buffer) {
      gl->DeleteBuffers(1, &index_buffer);
    }
    gl->DeleteProgram(program);
    gl->DeleteTextures(1, &cubemap_texture);
    gl->DeleteVertexArraysOES(1, &vao);
    return nullptr;
  }

  gl->BindBuffer(GL_ARRAY_BUFFER, vertex_buffer);
  gl->BufferData(GL_ARRAY_BUFFER, sizeof(kQuadVertices), kQuadVertices,
                 GL_STATIC_DRAW);

  gl->BindBuffer(GL_ELEMENT_ARRAY_BUFFER, index_buffer);
  gl->BufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(kQuadIndices), kQuadIndices,
                 GL_STATIC_DRAW);

  // Set up position attribute.
  gl->VertexAttribPointer(position_handle, 2, GL_FLOAT, false, 0, nullptr);
  gl->EnableVertexAttribArray(position_handle);

  owned_texture_ = cubemap_texture;
  copy_program_ = program;
  position_handle_ = position_handle;
  face_index_uniform_ = face_index_uniform;
  texture_uniform_ = texture_uniform;
  vao_ = vao;
  vertex_buffer_ = vertex_buffer;
  index_buffer_ = index_buffer;

  return MakeGarbageCollected<WebGLUnownedTexture>(context(), owned_texture_,
                                                   GL_TEXTURE_CUBE_MAP);
}

void XRWebGLCubemapSwapChain::SetLayer(XRCompositionLayer* layer) {
  XRWebGLSwapChain::SetLayer(layer);
  wrapped_swapchain_->SetLayer(layer);
}

void XRWebGLCubemapSwapChain::OnFrameStart() {
  XRWebGLSwapChain::OnFrameStart();
  wrapped_swapchain_->OnFrameStart();
}

void XRWebGLCubemapSwapChain::OnFrameEnd() {
  SyncContextGeneration();
  if (!texture_was_queried()) {
    wrapped_swapchain_->OnFrameEnd();
    return;
  }

  gpu::gles2::GLES2Interface* gl = context()->ContextGL();
  WebGLFramebuffer* framebuffer = gl ? GetFramebuffer() : nullptr;
  if (!framebuffer) {
    ResetTextureQueried();
    wrapped_swapchain_->OnFrameEnd();
    return;
  }

  // Copy from the layer's texture to the side-by-side wrapped texture.
  WebGLUnownedTexture* source_texture = GetCurrentTexture();
  if (!source_texture || !source_texture->Validate(context()) ||
      !source_texture->HasObject() || !copy_program_ || !vertex_buffer_ ||
      !index_buffer_ || position_handle_ < 0 || face_index_uniform_ < 0 ||
      texture_uniform_ < 0) {
    ResetTextureQueried();
    wrapped_swapchain_->OnFrameEnd();
    return;
  }

  WebGLUnownedTexture* target_texture = wrapped_swapchain_->GetCurrentTexture();
  if (!target_texture || !target_texture->Validate(context()) ||
      !target_texture->HasObject()) {
    ResetTextureQueried();
    wrapped_swapchain_->OnFrameEnd();
    return;
  }

  CHECK_EQ(descriptor().width, descriptor().height);
  CHECK_EQ(wrapped_swapchain_->descriptor().width, descriptor().width);
  CHECK_EQ(wrapped_swapchain_->descriptor().height, descriptor().height);

  {
    ScopedXRWebGLStateRestorer restorer(context(), GL_TEXTURE_CUBE_MAP);

    gl->ActiveTexture(GL_TEXTURE0);
    gl->BindTexture(GL_TEXTURE_CUBE_MAP,
                    source_texture->Object());  // Source cubemap

    gl->UseProgram(copy_program_);
    gl->Uniform1i(texture_uniform_, 0);

    gl->BindVertexArrayOES(vao_);

    gl->BindFramebuffer(GL_FRAMEBUFFER, framebuffer->Object());
    gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                             GL_TEXTURE_2D, target_texture->Object(), 0);

    const GLenum draw_buffers[] = {GL_COLOR_ATTACHMENT0};
    gl->DrawBuffersEXT(1, draw_buffers);

    // 6 faces are placed as 3 tiles per row.
    for (int i = 0; i < 6; ++i) {
      gl->Viewport(descriptor().width * (i % 3), descriptor().height * (i / 3),
                   descriptor().width, descriptor().height);
      gl->Uniform1f(face_index_uniform_, i);
      gl->DrawElements(GL_TRIANGLES, std::size(kQuadIndices), GL_UNSIGNED_SHORT,
                       nullptr);
    }

    gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                             GL_TEXTURE_2D, 0, 0);
  }

  wrapped_swapchain_->OnFrameEnd();

  // Intentionally not calling ResetCurrentTexture() here to keep the previously
  // produced texture for the next frame.
}

std::unique_ptr<SharedImageHolder>
XRWebGLCubemapSwapChain::TransferToSharedImageHolder() {
  SyncContextGeneration();
  return wrapped_swapchain_->TransferToSharedImageHolder();
}

std::unique_ptr<SharedImageHolder>
XRWebGLCubemapSwapChain::DoneWithSharedBuffer() {
  SyncContextGeneration();
  return wrapped_swapchain_->DoneWithSharedBuffer();
}

void XRWebGLCubemapSwapChain::Trace(Visitor* visitor) const {
  visitor->Trace(wrapped_swapchain_);
  XRWebGLSwapChain::Trace(visitor);
}

}  // namespace blink
