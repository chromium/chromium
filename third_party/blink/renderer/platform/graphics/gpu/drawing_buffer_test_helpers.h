// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_GRAPHICS_GPU_DRAWING_BUFFER_TEST_HELPERS_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_GRAPHICS_GPU_DRAWING_BUFFER_TEST_HELPERS_H_

#include <array>
#include <utility>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "cc/test/stub_decode_cache.h"
#include "components/viz/test/test_context_provider.h"
#include "gpu/command_buffer/client/webgpu_interface.h"
#include "gpu/command_buffer/common/capabilities.h"
#include "gpu/config/gpu_feature_info.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/web_graphics_context_3d_provider.h"
#include "third_party/blink/renderer/platform/graphics/gpu/drawing_buffer.h"
#include "third_party/blink/renderer/platform/graphics/gpu/extensions_3d_util.h"
#include "third_party/blink/renderer/platform/graphics/test/test_webgraphics_shared_image_interface_provider.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "ui/gl/gpu_preference.h"

namespace blink {

enum {
  kInitialWidth = 100,
  kInitialHeight = 100,
  kAlternateHeight = 50,
};

enum UseMultisampling {
  kDisableMultisampling,
  kEnableMultisampling,
};

class SharedImageInterfaceForTests : public gpu::TestSharedImageInterface {
 public:
  using gpu::TestSharedImageInterface::CreateSharedImage;

  scoped_refptr<gpu::ClientSharedImage> CreateSharedImage(
      const gpu::SharedImageInfo& si_info,
      gpu::SurfaceHandle surface_handle,
      std::optional<gpu::SharedImagePoolId> pool_id) override {
    if (fail_shared_image_creation_) {
      return nullptr;
    }
    return gpu::TestSharedImageInterface::CreateSharedImage(
        si_info, surface_handle, pool_id);
  }

  void SetFailSharedImageCreation(bool fail) {
    fail_shared_image_creation_ = fail;
  }

 private:
  ~SharedImageInterfaceForTests() override = default;

  bool fail_shared_image_creation_ = false;
};

class WebGraphicsContext3DProviderForTests
    : public WebGraphicsContext3DProvider {
 public:
  WebGraphicsContext3DProviderForTests(
      std::unique_ptr<gpu::gles2::GLES2Interface> gl)
      : gl_(std::move(gl)),
        test_shared_image_interface_(
            base::MakeRefCounted<SharedImageInterfaceForTests>()) {
    webgl_preferences_.max_active_webgl_contexts = 16;
    webgl_preferences_.max_active_webgl_contexts_on_worker = 16;
  }
  WebGraphicsContext3DProviderForTests(
      std::unique_ptr<gpu::webgpu::WebGPUInterface> webgpu)
      : webgpu_(std::move(webgpu)),
        test_shared_image_interface_(
            base::MakeRefCounted<SharedImageInterfaceForTests>()) {}

  gpu::InterfaceBase* InterfaceBase() override { return gl_.get(); }
  gpu::gles2::GLES2Interface* ContextGL() override { return gl_.get(); }
  gpu::raster::RasterInterface* RasterInterface() override { return nullptr; }
  bool IsContextLost() override { return false; }
  gpu::webgpu::WebGPUInterface* WebGPUInterface() override {
    return webgpu_.get();
  }
  gpu::ContextSupport* ContextSupport() override { return nullptr; }

  bool BindToCurrentSequence() override { return true; }
  const gpu::Capabilities& GetCapabilities() const override {
    return capabilities_;
  }
  const gpu::GpuFeatureInfo& GetGpuFeatureInfo() const override {
    return gpu_feature_info_;
  }
  const WebglPreferences& GetWebglPreferences() const override {
    return webgl_preferences_;
  }
  void SetLostContextCallback(base::RepeatingClosure) override {}
  void SetErrorMessageCallback(
      base::RepeatingCallback<void(const char*, int32_t id)>) override {}
  cc::ImageDecodeCache* ImageDecodeCache() override {
    return &image_decode_cache_;
  }
  SharedImageInterfaceForTests* SharedImageInterface() override {
    return test_shared_image_interface_.get();
  }
  viz::RasterContextProvider* RasterContextProvider() const override {
    return nullptr;
  }

  gpu::GpuFeatureInfo& GetMutableGpuFeatureInfo() { return gpu_feature_info_; }

 private:
  cc::StubDecodeCache image_decode_cache_;
  std::unique_ptr<gpu::gles2::GLES2Interface> gl_;
  std::unique_ptr<gpu::webgpu::WebGPUInterface> webgpu_;
  gpu::Capabilities capabilities_;
  gpu::GpuFeatureInfo gpu_feature_info_;
  WebglPreferences webgl_preferences_;
  scoped_refptr<SharedImageInterfaceForTests> test_shared_image_interface_;
};

class GLES2InterfaceForTests : public gpu::gles2::GLES2InterfaceStub,
                               public DrawingBuffer::Client {
 public:
  // GLES2InterfaceStub implementation:
  void BindTexture(GLenum target, GLuint texture) override {
    if (target == GL_TEXTURE_2D)
      state_.active_texture2d_binding = texture;
    if (target == GL_TEXTURE_2D_ARRAY) {
      state_.active_texture2darray_binding = texture;
    }
    if (target == GL_TEXTURE_CUBE_MAP)
      state_.active_texturecubemap_binding = texture;
    bound_textures_.insert(target, texture);
  }

  void BindFramebuffer(GLenum target, GLuint framebuffer) override {
    switch (target) {
      case GL_FRAMEBUFFER:
        state_.draw_framebuffer_binding = framebuffer;
        state_.read_framebuffer_binding = framebuffer;
        break;
      case GL_DRAW_FRAMEBUFFER:
        state_.draw_framebuffer_binding = framebuffer;
        break;
      case GL_READ_FRAMEBUFFER:
        state_.read_framebuffer_binding = framebuffer;
        break;
      default:
        break;
    }
  }

  void DrawBuffersEXT(GLsizei count, const GLenum* bufs) override {
    if (count > 0) {
      CHECK(bufs);
      CHECK_NE(state_.draw_framebuffer_binding, 0u);
      framebuffer_draw_buffer_.Set(state_.draw_framebuffer_binding, *bufs);
    }
  }

  void Clear(GLbitfield mask) override {
    if (mask & GL_COLOR_BUFFER_BIT) {
      color_clear_draw_buffers_.emplace_back(
          state_.draw_framebuffer_binding,
          DrawBufferForFramebuffer(state_.draw_framebuffer_binding));
    }
  }

  void BindRenderbuffer(GLenum target, GLuint renderbuffer) override {
    state_.renderbuffer_binding = renderbuffer;
  }

  void Enable(GLenum cap) override {
    if (cap == GL_SCISSOR_TEST)
      state_.scissor_enabled = true;
  }

  void Disable(GLenum cap) override {
    if (cap == GL_SCISSOR_TEST)
      state_.scissor_enabled = false;
  }

  void ClearColor(GLfloat red,
                  GLfloat green,
                  GLfloat blue,
                  GLfloat alpha) override {
    state_.clear_color[0] = red;
    state_.clear_color[1] = green;
    state_.clear_color[2] = blue;
    state_.clear_color[3] = alpha;
  }

  void ClearDepthf(GLfloat depth) override { state_.clear_depth = depth; }

  void ClearStencil(GLint s) override { state_.clear_stencil = s; }

  void ColorMask(GLboolean red,
                 GLboolean green,
                 GLboolean blue,
                 GLboolean alpha) override {
    state_.color_mask[0] = red;
    state_.color_mask[1] = green;
    state_.color_mask[2] = blue;
    state_.color_mask[3] = alpha;
  }

  void DepthMask(GLboolean flag) override { state_.depth_mask = flag; }

  void StencilMask(GLuint mask) override { state_.stencil_mask = mask; }

  void StencilMaskSeparate(GLenum face, GLuint mask) override {
    if (face == GL_FRONT)
      state_.stencil_mask = mask;
  }

  void PixelStorei(GLenum pname, GLint param) override {
    if (pname == GL_PACK_ALIGNMENT)
      state_.pack_alignment = param;
  }

  void BindBuffer(GLenum target, GLuint buffer) override {
    switch (target) {
      case GL_PIXEL_UNPACK_BUFFER:
        state_.pixel_unpack_buffer_binding = buffer;
        break;
      case GL_PIXEL_PACK_BUFFER:
        state_.pixel_pack_buffer_binding = buffer;
        break;
      default:
        break;
    }
  }

  GLenum CheckFramebufferStatus(GLenum target) override {
    ++check_framebuffer_status_call_count_;
    if (fail_check_framebuffer_status_on_call_ > 0 &&
        check_framebuffer_status_call_count_ !=
            fail_check_framebuffer_status_on_call_) {
      return GL_FRAMEBUFFER_COMPLETE;
    }
    return framebuffer_status_;
  }

  GLenum GetError() override {
    GLenum err = next_gl_error_;
    next_gl_error_ = GL_NO_ERROR;
    return err;
  }

  // If `fail_on_nth_call` is 0, all CheckFramebufferStatus calls return
  // `status`. Otherwise, only the Nth call (1-indexed) returns `status` and
  // all other calls return GL_FRAMEBUFFER_COMPLETE.
  void SetFramebufferStatus(GLenum status, int fail_on_nth_call = 0) {
    framebuffer_status_ = status;
    fail_check_framebuffer_status_on_call_ = fail_on_nth_call;
    check_framebuffer_status_call_count_ = 0;
  }

  void SetNextGLError(GLenum error) { next_gl_error_ = error; }

  const GLubyte* GetString(GLenum name) override {
    return reinterpret_cast<const GLubyte*>(
        name == GL_EXTENSIONS ? "GL_OES_packed_depth_stencil" : "");
  }

  void GetIntegerv(GLenum pname, GLint* value) override {
    switch (pname) {
      case GL_DRAW_FRAMEBUFFER_BINDING:
        *value = state_.draw_framebuffer_binding;
        break;
      case GL_READ_FRAMEBUFFER_BINDING:
        *value = state_.read_framebuffer_binding;
        break;
      case GL_MAX_VIEWPORT_DIMS:
        value[0] = 4096;
        // SAFETY: OpenGL ES 2.0 specifies that GL_MAX_VIEWPORT_DIMS writes two
        // GLint values into `value`.
        UNSAFE_BUFFERS(value[1] = 4096);
        break;
      case GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS:
        *value = 8;
        break;
      case GL_MAX_TEXTURE_SIZE:
      case GL_MAX_RENDERBUFFER_SIZE:
        *value = 1024;
        break;
      default:
        break;
    }
  }

  void TexImage2D(GLenum target,
                  GLint level,
                  GLint internalformat,
                  GLsizei width,
                  GLsizei height,
                  GLint border,
                  GLenum format,
                  GLenum type,
                  const void* pixels) override {
    if (target == GL_TEXTURE_2D && !level) {
      texture_sizes_.Set(bound_textures_.find(target)->value,
                         gfx::Size(width, height));
    }
  }

  void GenTextures(GLsizei n, GLuint* textures) override;
  void GenRenderbuffers(GLsizei n, GLuint* renderbuffers) override;
  void GenFramebuffers(GLsizei n, GLuint* framebuffers) override;
  void DeleteFramebuffers(GLsizei n, const GLuint* framebuffers) override;
  void DeleteRenderbuffers(GLsizei n, const GLuint* renderbuffers) override;

  // ImplementationBase implementation
  void GenSyncTokenCHROMIUM(GLbyte* sync_token) override;

  MOCK_METHOD1(CreateAndTexStorage2DSharedImageCHROMIUMMock,
               void(const GLbyte*));
  GLuint CreateAndTexStorage2DSharedImageCHROMIUM(
      const GLbyte* mailbox) override {
    CreateAndTexStorage2DSharedImageCHROMIUMMock(mailbox);
    GLuint texture_id;
    GenTextures(1, &texture_id);
    last_imported_shared_image_.SetZero();
    last_imported_shared_image_.SetName(
        reinterpret_cast<const gpu::Mailbox*>(mailbox)->name);
    return texture_id;
  }

  GLenum GetGraphicsResetStatusKHR() override {
    return context_lost_ ? GL_GUILTY_CONTEXT_RESET_ARB : GL_NO_ERROR;
  }
  void SetContextLost(bool lost) { context_lost_ = lost; }

  MOCK_METHOD1(WaitSyncTokenCHROMIUMMock, void(const GLbyte* sync_token));
  void WaitSyncTokenCHROMIUM(const GLbyte* sync_token) override {
    // SAFETY: The CHROMIUM_sync_point GL API requires `sync_token` to point to
    // a GL_SYNC_TOKEN_SIZE_CHROMIUM-byte sync token, and sync_token.h
    // static_asserts that gpu::SyncToken fits in it. In these tests, callers
    // (e.g. gpu::ClientSharedImage on behalf of DrawingBuffer) pass a
    // gpu::SyncToken's data.
    base::byte_span_from_ref(base::allow_nonunique_obj,
                             most_recently_waited_sync_token_)
        .copy_from(base::as_bytes(
            UNSAFE_BUFFERS(base::span(sync_token, sizeof(gpu::SyncToken)))));
    WaitSyncTokenCHROMIUMMock(sync_token);
  }

  // DrawingBuffer::Client implementation.
  bool DrawingBufferClientIsBoundForDraw() override {
    return !state_.draw_framebuffer_binding;
  }
  void DrawingBufferClientRestoreScissorTest() override {
    state_.scissor_enabled = saved_state_.scissor_enabled;
  }
  void DrawingBufferClientRestoreRasterizerDiscard() override {}
  void DrawingBufferClientRestoreMaskAndClearValues() override {
    state_.color_mask = saved_state_.color_mask;
    state_.clear_depth = saved_state_.clear_depth;
    state_.clear_stencil = saved_state_.clear_stencil;

    state_.clear_color = saved_state_.clear_color;
    state_.depth_mask = saved_state_.depth_mask;
    state_.stencil_mask = saved_state_.stencil_mask;
  }
  void DrawingBufferClientRestorePixelPackParameters() override {
    // TODO(zmo): restore ES3 pack parameters?
    state_.pack_alignment = saved_state_.pack_alignment;
  }
  void DrawingBufferClientRestoreTexture2DBinding() override {
    state_.active_texture2d_binding = saved_state_.active_texture2d_binding;
  }
  void DrawingBufferClientRestoreTexture2DArrayBinding() override {
    state_.active_texture2darray_binding =
        saved_state_.active_texture2darray_binding;
  }
  void DrawingBufferClientRestoreTextureCubeMapBinding() override {
    state_.active_texturecubemap_binding =
        saved_state_.active_texturecubemap_binding;
  }
  void DrawingBufferClientRestoreRenderbufferBinding() override {
    state_.renderbuffer_binding = saved_state_.renderbuffer_binding;
  }
  void DrawingBufferClientRestoreFramebufferBinding() override {
    state_.draw_framebuffer_binding = saved_state_.draw_framebuffer_binding;
    state_.read_framebuffer_binding = saved_state_.read_framebuffer_binding;
  }
  void DrawingBufferClientRestorePixelUnpackBufferBinding() override {
    state_.pixel_unpack_buffer_binding =
        saved_state_.pixel_unpack_buffer_binding;
  }
  void DrawingBufferClientRestorePixelPackBufferBinding() override {
    state_.pixel_pack_buffer_binding = saved_state_.pixel_pack_buffer_binding;
  }
  bool DrawingBufferClientUserAllocatedMultisampledRenderbuffers() override {
    // Not unit tested yet. Tested with end-to-end tests.
    return false;
  }
  void DrawingBufferClientForceLostContextWithAutoRecovery(
      const char* reason) override {
    ++force_lost_context_count_;
  }
  int ForceLostContextCount() const { return force_lost_context_count_; }
  void DrawingBufferClientInterruptPixelLocalStorage() override {
    // Not unit tested yet. Tested with end-to-end tests.
  }
  void DrawingBufferClientRestorePixelLocalStorage() override {
    // Not unit tested yet. Tested with end-to-end tests.
  }
  void DrawingBufferClientInitializeLayer(cc::Layer* layer) override {
    // Not unit tested yet. Tested with end-to-end tests.
  }

  // Testing methods.
  gpu::SyncToken MostRecentlyWaitedSyncToken() const {
    return most_recently_waited_sync_token_;
  }
  GLuint NextImageIdToBeCreated() const { return current_image_id_; }
  gfx::Size MostRecentlyProducedSize() const {
    return most_recently_produced_size_;
  }

  // Saves current GL state for later verification.
  void SaveState() { saved_state_ = state_; }
  void VerifyStateHasNotChangedSinceSave() const {
    EXPECT_EQ(state_.clear_color, saved_state_.clear_color);
    EXPECT_EQ(state_.color_mask, saved_state_.color_mask);
    EXPECT_EQ(state_.clear_depth, saved_state_.clear_depth);
    EXPECT_EQ(state_.clear_stencil, saved_state_.clear_stencil);
    EXPECT_EQ(state_.depth_mask, saved_state_.depth_mask);
    EXPECT_EQ(state_.stencil_mask, saved_state_.stencil_mask);
    EXPECT_EQ(state_.pack_alignment, saved_state_.pack_alignment);
    EXPECT_EQ(state_.active_texture2d_binding,
              saved_state_.active_texture2d_binding);
    EXPECT_EQ(state_.active_texture2darray_binding,
              saved_state_.active_texture2darray_binding);
    EXPECT_EQ(state_.active_texturecubemap_binding,
              saved_state_.active_texturecubemap_binding);
    EXPECT_EQ(state_.renderbuffer_binding, saved_state_.renderbuffer_binding);
    EXPECT_EQ(state_.draw_framebuffer_binding,
              saved_state_.draw_framebuffer_binding);
    EXPECT_EQ(state_.read_framebuffer_binding,
              saved_state_.read_framebuffer_binding);
    EXPECT_EQ(state_.pixel_unpack_buffer_binding,
              saved_state_.pixel_unpack_buffer_binding);
    EXPECT_EQ(state_.pixel_pack_buffer_binding,
              saved_state_.pixel_pack_buffer_binding);
  }

  const gpu::Mailbox& last_imported_shared_image() {
    return last_imported_shared_image_;
  }

  GLuint BoundDrawFramebuffer() const {
    return state_.draw_framebuffer_binding;
  }

  GLenum DrawBufferForFramebuffer(GLuint fbo) const {
    if (fbo == 0) {
      return GL_NONE;
    }
    auto it = framebuffer_draw_buffer_.find(fbo);
    return it != framebuffer_draw_buffer_.end() ? it->value
                                                : GL_COLOR_ATTACHMENT0;
  }

  void ClearRecordedColorClears() { color_clear_draw_buffers_.clear(); }

  const Vector<std::pair<GLuint, GLenum>>& ColorClearDrawBuffers() const {
    return color_clear_draw_buffers_;
  }

  void ResetDeleteCounts() {
    deleted_framebuffers_count_ = 0;
    deleted_renderbuffers_count_ = 0;
  }
  int DeletedFramebuffersCount() const { return deleted_framebuffers_count_; }
  int DeletedRenderbuffersCount() const { return deleted_renderbuffers_count_; }

 private:
  int deleted_framebuffers_count_ = 0;
  int deleted_renderbuffers_count_ = 0;
  // The target to use when binding a texture to a Chromium image.
#if BUILDFLAG(IS_MAC)
  static constexpr GLuint kImageCHROMIUMTarget = GC3D_TEXTURE_RECTANGLE_ARB;
#else
  static constexpr GLuint kImageCHROMIUMTarget = GL_TEXTURE_2D;
#endif

  HashMap<GLenum, GLuint> bound_textures_;

  // State tracked to verify that it is restored correctly.
  struct State {
    bool scissor_enabled = false;

    std::array<GLfloat, 4> clear_color = {0, 0, 0, 0};
    GLfloat clear_depth = 0;
    GLint clear_stencil = 0;

    std::array<GLboolean, 4> color_mask = {0, 0, 0, 0};
    GLboolean depth_mask = 0;
    GLuint stencil_mask = 0;

    GLint pack_alignment = 4;

    // The bound 2D texture for the active texture unit.
    GLuint active_texture2d_binding = 0;
    // The bound 2D array texture for the active texture unit.
    GLuint active_texture2darray_binding = 0;
    // The bound cube map texture for the active texture unit.
    GLuint active_texturecubemap_binding = 0;
    GLuint renderbuffer_binding = 0;
    GLuint draw_framebuffer_binding = 0;
    GLuint read_framebuffer_binding = 0;
    GLuint pixel_unpack_buffer_binding = 0;
    GLuint pixel_pack_buffer_binding = 0;
  };
  State state_;
  State saved_state_;

  gpu::SyncToken most_recently_waited_sync_token_;
  gfx::Size most_recently_produced_size_;
  GLuint current_image_id_ = 1;
  HashMap<GLuint, gfx::Size> texture_sizes_;
  HashMap<GLuint, gfx::Size> image_sizes_;
  HashMap<GLuint, GLuint> image_to_texture_map_;
  HashMap<GLuint, GLenum> framebuffer_draw_buffer_;
  Vector<std::pair<GLuint, GLenum>> color_clear_draw_buffers_;
  gpu::Mailbox last_imported_shared_image_;
  bool context_lost_ = false;
  GLenum framebuffer_status_ = GL_FRAMEBUFFER_COMPLETE;
  int fail_check_framebuffer_status_on_call_ = 0;
  int check_framebuffer_status_call_count_ = 0;
  GLenum next_gl_error_ = GL_NO_ERROR;
  int force_lost_context_count_ = 0;
};

class DrawingBufferForTests : public DrawingBuffer {
 public:
  static scoped_refptr<DrawingBufferForTests> Create(
      std::unique_ptr<WebGraphicsContext3DProvider> context_provider,
      std::unique_ptr<TestWebGraphicsSharedImageInterfaceProvider>
          shared_image_interface_provider_for_sw,
      const Platform::WebGLContextInfo& context_info,
      DrawingBuffer::Client* client,
      const gfx::Size& size,
      PreserveDrawingBuffer preserve,
      UseMultisampling use_multisampling,
      bool desynchronized = false,
      bool want_depth = false,
      bool want_stencil = false) {
    std::unique_ptr<Extensions3DUtil> extensions_util =
        Extensions3DUtil::Create(context_provider->ContextGL());
    scoped_refptr<DrawingBufferForTests> drawing_buffer = base::AdoptRef(
        new DrawingBufferForTests(std::move(context_provider), context_info,
                                  std::move(extensions_util), client, preserve,
                                  desynchronized, want_depth, want_stencil));
    if (!drawing_buffer->Initialize(
            size, use_multisampling != kDisableMultisampling)) {
      drawing_buffer->BeginDestruction();
      return nullptr;
    }
    drawing_buffer->SetSharedImageInterfaceProviderForSoftwareRenderingTest(
        std::move(shared_image_interface_provider_for_sw));

    return drawing_buffer;
  }

  DrawingBufferForTests(
      std::unique_ptr<WebGraphicsContext3DProvider> context_provider,
      const Platform::WebGLContextInfo& context_info,
      std::unique_ptr<Extensions3DUtil> extensions_util,
      DrawingBuffer::Client* client,
      PreserveDrawingBuffer preserve,
      bool desynchronized,
      bool want_depth,
      bool want_stencil)
      : DrawingBuffer(std::move(context_provider),
                      context_info,
                      desynchronized,
                      std::move(extensions_util),
                      client,
                      false /* discardFramebufferSupported */,
                      false /* textureStorageEnabled */,
                      true /* wantAlphaChannel */,
                      true /* premultipliedAlpha */,
                      preserve,
                      Platform::kWebGL1ContextType,
                      want_depth,
                      want_stencil,
                      PredefinedColorSpace::kSRGB,
                      gfx::HDRMetadata(),
                      gl::GpuPreference::kHighPerformance),
        live_(nullptr) {}

  ~DrawingBufferForTests() override {
    if (live_)
      *live_ = false;
  }

  GLES2InterfaceForTests* ContextGLForTests() {
    return static_cast<GLES2InterfaceForTests*>(ContextGL());
  }

  blink::SharedImageInterfaceForTests* SharedImageInterfaceForTests() {
    return static_cast<blink::SharedImageInterfaceForTests*>(
        ContextProvider()->SharedImageInterface());
  }

  raw_ptr<bool> live_;

  void SetSharedImageInterfaceProviderForSoftwareRenderingTest(
      std::unique_ptr<WebGraphicsSharedImageInterfaceProvider> sii_provider) {
    DrawingBuffer::SetSharedImageInterfaceProviderForSoftwareRenderingTest(
        std::move(sii_provider));
  }

  int RecycledSoftwareResourceCount() const {
    return DrawingBuffer::RecycledSoftwareResourceCountForTesting();
  }

  bool HasBackColorBufferForTesting() const {
    return DrawingBuffer::HasBackColorBufferForTesting();
  }

  bool HasMultisampleRenderbufferForTesting() const {
    return DrawingBuffer::HasMultisampleRenderbufferForTesting();
  }

  bool HasDepthStencilBufferForTesting() const {
    return DrawingBuffer::HasDepthStencilBufferForTesting();
  }
};

}  // blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_GRAPHICS_GPU_DRAWING_BUFFER_TEST_HELPERS_H_
