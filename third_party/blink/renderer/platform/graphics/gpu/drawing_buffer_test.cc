/*
 * Copyright (C) 2013 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/platform/graphics/gpu/drawing_buffer.h"

#include <array>
#include <memory>

#include "base/compiler_specific.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "cc/layers/layer.h"
#include "components/viz/common/resources/release_callback.h"
#include "components/viz/common/resources/transferable_resource.h"
#include "components/viz/test/test_context_provider.h"
#include "gpu/command_buffer/client/gles2_interface_stub.h"
#include "gpu/command_buffer/common/mailbox.h"
#include "gpu/command_buffer/common/sync_token.h"
#include "gpu/config/gpu_finch_features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/renderer/platform/graphics/exported_canvas_resource.h"
#include "third_party/blink/renderer/platform/graphics/gpu/canvas_utils.h"
#include "third_party/blink/renderer/platform/graphics/gpu/drawing_buffer_test_helpers.h"
#include "third_party/blink/renderer/platform/graphics/static_bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_compositing_test_platform.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_test_utils.h"
#include "third_party/blink/renderer/platform/graphics/test/test_webgraphics_shared_image_interface_provider.h"
#include "third_party/blink/renderer/platform/testing/layer_tree_host_embedder.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "ui/gl/gpu_preference.h"
#include "v8/include/v8.h"

using testing::Test;
using testing::_;

namespace blink {

MATCHER_P(SyncTokenEq, token, "") {
  return *reinterpret_cast<const gpu::SyncToken*>(arg) == token;
}

class DrawingBufferTest : public Test {
 protected:
  void SetUp() override { Init(kDisableMultisampling); }

  void TearDown() override { SharedGpuContext::Reset(); }

  void Init(UseMultisampling use_multisampling) {
    test_context_provider_ = viz::TestContextProvider::CreateRaster();
    InitializeSharedGpuContext(test_context_provider_.get());

    gfx::Size initial_size(kInitialWidth, kInitialHeight);
    auto gl = std::make_unique<GLES2InterfaceForTests>();
    auto provider =
        std::make_unique<WebGraphicsContext3DProviderForTests>(std::move(gl));
    GLES2InterfaceForTests* gl_ =
        static_cast<GLES2InterfaceForTests*>(provider->ContextGL());
    Platform::WebGLContextInfo context_info;
    context_info.using_gpu_compositing = true;
    drawing_buffer_ = DrawingBufferForTests::Create(
        std::move(provider), /*shared_image_interface_provider_for_sw=*/nullptr,
        context_info, gl_, initial_size, DrawingBuffer::kPreserve,
        use_multisampling);
    CHECK(drawing_buffer_);
    SetAndSaveRestoreState(false);
  }

  // Initialize GL state with unusual values, to verify that they are restored.
  // The |invert| parameter will reverse all boolean parameters, so that all
  // values are tested.
  void SetAndSaveRestoreState(bool invert) {
    GLES2InterfaceForTests* gl_ = drawing_buffer_->ContextGLForTests();
    GLboolean scissor_enabled = !invert;
    std::array<GLfloat, 4> clear_color = {0.1, 0.2, 0.3, 0.4};
    GLfloat clear_depth = 0.8;
    GLint clear_stencil = 37;
    std::array<GLboolean, 4> color_mask = {invert, !invert, !invert, invert};
    GLboolean depth_mask = invert;
    GLboolean stencil_mask = invert;
    GLint pack_alignment = 7;
    GLuint active_texture2d_binding = 0xbeef1;
    GLuint renderbuffer_binding = 0xbeef2;
    GLuint draw_framebuffer_binding = 0xbeef3;
    GLuint read_framebuffer_binding = 0xbeef4;
    GLuint pixel_unpack_buffer_binding = 0xbeef5;

    if (scissor_enabled)
      gl_->Enable(GL_SCISSOR_TEST);
    else
      gl_->Disable(GL_SCISSOR_TEST);

    gl_->ClearColor(clear_color[0], clear_color[1], clear_color[2],
                    clear_color[3]);
    gl_->ClearDepthf(clear_depth);
    gl_->ClearStencil(clear_stencil);
    gl_->ColorMask(color_mask[0], color_mask[1], color_mask[2], color_mask[3]);
    gl_->DepthMask(depth_mask);
    gl_->StencilMask(stencil_mask);
    gl_->PixelStorei(GL_PACK_ALIGNMENT, pack_alignment);
    gl_->BindTexture(GL_TEXTURE_2D, active_texture2d_binding);
    gl_->BindRenderbuffer(GL_RENDERBUFFER, renderbuffer_binding);
    gl_->BindFramebuffer(GL_DRAW_FRAMEBUFFER, draw_framebuffer_binding);
    gl_->BindFramebuffer(GL_READ_FRAMEBUFFER, read_framebuffer_binding);
    gl_->BindBuffer(GL_PIXEL_UNPACK_BUFFER, pixel_unpack_buffer_binding);

    gl_->SaveState();
  }

  void VerifyStateWasRestored() {
    GLES2InterfaceForTests* gl_ = drawing_buffer_->ContextGLForTests();
    gl_->VerifyStateHasNotChangedSinceSave();
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> platform_;
  scoped_refptr<viz::TestContextProvider> test_context_provider_;
  scoped_refptr<DrawingBufferForTests> drawing_buffer_;
};

class DrawingBufferTestMultisample : public DrawingBufferTest {
 protected:
  void SetUp() override { Init(kEnableMultisampling); }
};

TEST_F(DrawingBufferTestMultisample, verifyMultisampleResolve) {
  // Initial state: already marked changed, multisampled
  EXPECT_FALSE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->ExplicitResolveOfMultisampleData());

  // Resolve the multisample buffer
  EXPECT_TRUE(drawing_buffer_->ResolveAndBindForReadAndDraw());

  // After resolve, acknowledge new content
  EXPECT_TRUE(drawing_buffer_->MarkContentsChanged());
  // No new content
  EXPECT_FALSE(drawing_buffer_->MarkContentsChanged());

  drawing_buffer_->BeginDestruction();
}

TEST_F(DrawingBufferTestMultisample,
       ClearFramebuffersPreservesResolveDrawBuffer) {
  constexpr GLenum kNone = GL_NONE;
  constexpr GLenum kColorAttachment0 = GL_COLOR_ATTACHMENT0;
  GLES2InterfaceForTests* gl = drawing_buffer_->ContextGLForTests();
  ASSERT_TRUE(drawing_buffer_->ExplicitResolveOfMultisampleData());

  drawing_buffer_->Bind(GL_FRAMEBUFFER);
  const GLuint default_fbo = gl->BoundDrawFramebuffer();
  ASSERT_TRUE(drawing_buffer_->ResolveAndBindForReadAndDraw());
  const GLuint resolve_fbo = gl->BoundDrawFramebuffer();
  ASSERT_NE(0u, default_fbo);
  ASSERT_NE(0u, resolve_fbo);
  ASSERT_NE(default_fbo, resolve_fbo);

  drawing_buffer_->Bind(GL_FRAMEBUFFER);
  gl->DrawBuffersEXT(1, &kNone);
  drawing_buffer_->SetDrawBuffer(kNone);

  gl->ClearRecordedColorClears();
  EXPECT_TRUE(drawing_buffer_->ClearFramebuffers(GL_COLOR_BUFFER_BIT));
  EXPECT_THAT(gl->ColorClearDrawBuffers(),
              testing::UnorderedElementsAre(
                  testing::Pair(resolve_fbo, kColorAttachment0),
                  testing::Pair(default_fbo, kColorAttachment0)));
  EXPECT_EQ(kNone, gl->DrawBufferForFramebuffer(default_fbo));
  EXPECT_EQ(kColorAttachment0, gl->DrawBufferForFramebuffer(resolve_fbo));

  drawing_buffer_->BeginDestruction();
}

TEST_F(DrawingBufferTest,
       ClearFramebuffersRestoresDrawBufferWhenNotMultisampled) {
  constexpr GLenum kNone = GL_NONE;
  constexpr GLenum kColorAttachment0 = GL_COLOR_ATTACHMENT0;
  GLES2InterfaceForTests* gl = drawing_buffer_->ContextGLForTests();
  ASSERT_FALSE(drawing_buffer_->ExplicitResolveOfMultisampleData());

  drawing_buffer_->Bind(GL_FRAMEBUFFER);
  const GLuint default_fbo = gl->BoundDrawFramebuffer();
  ASSERT_NE(0u, default_fbo);
  gl->DrawBuffersEXT(1, &kNone);
  drawing_buffer_->SetDrawBuffer(kNone);

  gl->ClearRecordedColorClears();
  EXPECT_TRUE(drawing_buffer_->ClearFramebuffers(GL_COLOR_BUFFER_BIT));
  EXPECT_THAT(
      gl->ColorClearDrawBuffers(),
      testing::ElementsAre(testing::Pair(default_fbo, kColorAttachment0)));
  EXPECT_EQ(kNone, gl->DrawBufferForFramebuffer(default_fbo));

  drawing_buffer_->BeginDestruction();
}

TEST_F(DrawingBufferTest, VerifyResizingProperlyAffectsResources) {
  gpu::TestSharedImageInterface* sii =
      drawing_buffer_->SharedImageInterfaceForTests();

  VerifyStateWasRestored();
  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;

  gfx::Size initial_size(kInitialWidth, kInitialHeight);
  gfx::Size alternate_size(kInitialWidth, kAlternateHeight);

  // Produce one resource at size 100x100.
  EXPECT_FALSE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource,
                                                           &release_callback));
  VerifyStateWasRestored();
  EXPECT_EQ(initial_size, sii->MostRecentSize());

  // Resize to 100x50.
  drawing_buffer_->Resize(alternate_size);
  VerifyStateWasRestored();
  std::move(release_callback).Run(gpu::SyncToken(), false /* lostResource */);
  VerifyStateWasRestored();

  // Produce a resource at this size.
  EXPECT_TRUE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource,
                                                           &release_callback));
  EXPECT_EQ(alternate_size, sii->MostRecentSize());
  VerifyStateWasRestored();

  // Reset to initial size.
  drawing_buffer_->Resize(initial_size);
  VerifyStateWasRestored();
  SetAndSaveRestoreState(true);
  std::move(release_callback).Run(gpu::SyncToken(), false /* lostResource */);
  VerifyStateWasRestored();

  // Prepare another resource and verify that it's the correct size.
  EXPECT_TRUE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource,
                                                           &release_callback));
  EXPECT_EQ(initial_size, sii->MostRecentSize());
  VerifyStateWasRestored();

  // Prepare one final resource and verify that it's the correct size.
  std::move(release_callback).Run(gpu::SyncToken(), false /* lostResource */);
  EXPECT_TRUE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource,
                                                           &release_callback));
  VerifyStateWasRestored();
  EXPECT_EQ(initial_size, sii->MostRecentSize());
  std::move(release_callback).Run(gpu::SyncToken(), false /* lostResource */);
  drawing_buffer_->BeginDestruction();
}

TEST_F(DrawingBufferTest, VerifySharedImagesReleasedAfterReleaseCallback) {
  auto* sii = drawing_buffer_->SharedImageInterfaceForTests();

  viz::TransferableResource resource1;
  viz::ReleaseCallback release_callback1;
  viz::TransferableResource resource2;
  viz::ReleaseCallback release_callback2;
  viz::TransferableResource resource3;
  viz::ReleaseCallback release_callback3;

  // Produce resources.
  EXPECT_FALSE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->ClearFramebuffers(GL_STENCIL_BUFFER_BIT));
  VerifyStateWasRestored();
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource1,
                                                           &release_callback1));
  EXPECT_TRUE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->ClearFramebuffers(GL_DEPTH_BUFFER_BIT));
  VerifyStateWasRestored();
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource2,
                                                           &release_callback2));
  EXPECT_TRUE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->ClearFramebuffers(GL_COLOR_BUFFER_BIT));
  VerifyStateWasRestored();
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource3,
                                                           &release_callback3));

  EXPECT_EQ(sii->shared_image_count(), 4u);

  EXPECT_TRUE(drawing_buffer_->MarkContentsChanged());
  std::move(release_callback1).Run(gpu::SyncToken(), true /* lostResource */);
  resource1 = viz::TransferableResource();
  EXPECT_EQ(sii->shared_image_count(), 3u);

  std::move(release_callback2).Run(gpu::SyncToken(), true /* lostResource */);
  resource2 = viz::TransferableResource();
  EXPECT_EQ(sii->shared_image_count(), 2u);

  // The resource is not marked lost so it's recycled after the callback.
  std::move(release_callback3).Run(gpu::SyncToken(), false /* lostResource */);
  resource3 = viz::TransferableResource();
  EXPECT_EQ(sii->shared_image_count(), 2u);

  drawing_buffer_->BeginDestruction();
}

TEST_F(DrawingBufferTest, VerifyCachedRecycledResourcesAreKept) {
  const size_t kNumResources = DrawingBuffer::kDefaultColorBufferCacheLimit + 1;
  std::vector<viz::TransferableResource> resources(kNumResources);
  std::vector<viz::ReleaseCallback> release_callbacks(kNumResources);

  // Produce resources.
  for (size_t i = 0; i < kNumResources; ++i) {
    drawing_buffer_->MarkContentsChanged();
    EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(
        &resources[i], &release_callbacks[i]));
  }

  // Release resources.
  for (auto& release_callback : release_callbacks) {
    drawing_buffer_->MarkContentsChanged();
    std::move(release_callback).Run(gpu::SyncToken(), false /* lostResource */);
  }

  std::vector<viz::ReleaseCallback> recycled_release_callbacks(
      DrawingBuffer::kDefaultColorBufferCacheLimit);

  // The first recycled resource must be from the cache
  for (size_t i = 0; i < DrawingBuffer::kDefaultColorBufferCacheLimit; ++i) {
    viz::TransferableResource recycled_resource;
    viz::ReleaseCallback recycled_release_callback;
    drawing_buffer_->MarkContentsChanged();
    EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(
        &recycled_resource, &recycled_release_callbacks[i]));

    bool recycled = false;
    for (auto& resource : resources) {
      if (recycled_resource.mailbox() == resource.mailbox()) {
        recycled = true;
        break;
      }
    }
    EXPECT_TRUE(recycled);
  }

  // The next recycled resource must be a new resource.
  viz::TransferableResource next_recycled_resource;
  viz::ReleaseCallback next_recycled_release_callback;
  drawing_buffer_->MarkContentsChanged();
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(
      &next_recycled_resource, &next_recycled_release_callback));
  for (auto& resource : resources) {
    EXPECT_NE(resource.mailbox(), next_recycled_resource.mailbox());
  }
  recycled_release_callbacks.push_back(
      std::move(next_recycled_release_callback));

  // Cleanup
  for (auto& release_cb : recycled_release_callbacks) {
    std::move(release_cb).Run(gpu::SyncToken(), false /* lostResource */);
  }
  drawing_buffer_->BeginDestruction();
}

TEST_F(DrawingBufferTest, verifyInsertAndWaitSyncTokenCorrectly) {
  GLES2InterfaceForTests* gl_ = drawing_buffer_->ContextGLForTests();
  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;

  // Produce resources.
  EXPECT_FALSE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource,
                                                           &release_callback));

  // Pretend to release the resource. We should not wait for the sync token yet
  // because the returned buffer is not recycled.
  gpu::SyncToken wait_sync_token;
  gl_->GenSyncTokenCHROMIUM(wait_sync_token.GetData());
  EXPECT_CALL(*gl_, WaitSyncTokenCHROMIUMMock(SyncTokenEq(wait_sync_token)))
      .Times(0);
  std::move(release_callback).Run(wait_sync_token, false /* lostResource */);
  testing::Mock::VerifyAndClearExpectations(gl_);

  // The returned buffer will be recycled in PrepareTransferrableResource. Make
  // sure we wait for the sync token now.
  if (!base::FeatureList::IsEnabled(
          ::features::kUseAutomaticSyncTokenManagement)) {
    EXPECT_CALL(*gl_, WaitSyncTokenCHROMIUMMock(SyncTokenEq(wait_sync_token)))
        .Times(1);
  }
  EXPECT_TRUE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource,
                                                           &release_callback));
  testing::Mock::VerifyAndClearExpectations(gl_);

  // Release the resource and begin destruction. We will not wait on the sync
  // token because the buffer is not reused. SharedImageInterface, however, will
  // wait on the sync token before destruction.
  gl_->GenSyncTokenCHROMIUM(wait_sync_token.GetData());
  EXPECT_CALL(*gl_, WaitSyncTokenCHROMIUMMock(SyncTokenEq(wait_sync_token)))
      .Times(0);
  std::move(release_callback).Run(wait_sync_token, false /* lostResource */);
  drawing_buffer_->BeginDestruction();
  testing::Mock::VerifyAndClearExpectations(gl_);
}

TEST_F(DrawingBufferTest, TransferableResourcesAreNotOverlayCandidates) {
  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;

  // Produce a resource. The created resource should not be an overlay
  // candidate.
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource,
                                                           &release_callback));
  EXPECT_FALSE(resource.GetIsOverlayCandidate());

  drawing_buffer_->BeginDestruction();
}

TEST_F(
    DrawingBufferTest,
    TransferableResourcesAreOverlayCandidatesWhenUseOverlaysForWebGLIsEnabled) {
  ScopedCanvasUtils scoped_canvas_utils;
  SetUseOverlaysForWebGLForTesting(true);

  // Re-init drawing buffer to reconfigure its SharedImagePool.
  if (drawing_buffer_) {
    drawing_buffer_->BeginDestruction();
  }
  Init(kDisableMultisampling);

  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;

  // Produce a resource. The created resource should be an overlay candidate.
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource,
                                                           &release_callback));
  EXPECT_TRUE(resource.GetIsOverlayCandidate());

  drawing_buffer_->BeginDestruction();
}

TEST_F(DrawingBufferTest, VerifyResizingReallocatesImages) {
  GLES2InterfaceForTests* gl_ = drawing_buffer_->ContextGLForTests();
  gpu::TestSharedImageInterface* sii =
      drawing_buffer_->SharedImageInterfaceForTests();

  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;

  gfx::Size initial_size(kInitialWidth, kInitialHeight);
  gfx::Size alternate_size(kInitialWidth, kAlternateHeight);

  // There should be currently one back buffer and therefore one SharedImage.
  gpu::Mailbox mailbox1 = gl_->last_imported_shared_image();
  EXPECT_EQ(1u, sii->shared_image_count());
  EXPECT_TRUE(sii->CheckSharedImageExists(mailbox1));

  // Produce one resource at size 100x100. This should create another buffer and
  // therefore another SharedImage.
  EXPECT_CALL(*gl_, CreateAndTexStorage2DSharedImageCHROMIUMMock(_)).Times(1);
  EXPECT_FALSE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource,
                                                           &release_callback));
  EXPECT_EQ(initial_size, sii->MostRecentSize());
  EXPECT_EQ(initial_size, resource.GetSize());
  testing::Mock::VerifyAndClearExpectations(gl_);
  VerifyStateWasRestored();
  gpu::Mailbox mailbox2 = gl_->last_imported_shared_image();
  EXPECT_EQ(2u, sii->shared_image_count());
  EXPECT_TRUE(sii->CheckSharedImageExists(mailbox1));
  EXPECT_TRUE(sii->CheckSharedImageExists(mailbox2));
  EXPECT_EQ(mailbox2, resource.mailbox());

  // Resize to 100x50. The current backbuffer must be destroyed. The exported
  // resource should stay alive. A new backbuffer must be created.
  EXPECT_CALL(*gl_, CreateAndTexStorage2DSharedImageCHROMIUMMock(_)).Times(1);
  drawing_buffer_->Resize(alternate_size);
  VerifyStateWasRestored();
  gpu::Mailbox mailbox3 = gl_->last_imported_shared_image();
  EXPECT_EQ(2u, sii->shared_image_count());
  EXPECT_FALSE(sii->CheckSharedImageExists(mailbox1));
  EXPECT_TRUE(sii->CheckSharedImageExists(mailbox2));
  EXPECT_TRUE(sii->CheckSharedImageExists(mailbox3));
  testing::Mock::VerifyAndClearExpectations(gl_);

  // Return the exported resource. Now it should get destroyed too.
  std::move(release_callback).Run(gpu::SyncToken(), false /* lostResource */);
  resource = viz::TransferableResource();
  VerifyStateWasRestored();
  EXPECT_EQ(1u, sii->shared_image_count());
  EXPECT_FALSE(sii->CheckSharedImageExists(mailbox1));
  EXPECT_FALSE(sii->CheckSharedImageExists(mailbox2));
  EXPECT_TRUE(sii->CheckSharedImageExists(mailbox3));

  // Produce a resource at the new size.
  EXPECT_CALL(*gl_, CreateAndTexStorage2DSharedImageCHROMIUMMock(_)).Times(1);
  EXPECT_TRUE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource,
                                                           &release_callback));
  EXPECT_EQ(alternate_size, sii->MostRecentSize());
  EXPECT_EQ(alternate_size, resource.GetSize());
  gpu::Mailbox mailbox4 = gl_->last_imported_shared_image();
  EXPECT_EQ(2u, sii->shared_image_count());
  EXPECT_TRUE(sii->CheckSharedImageExists(mailbox3));
  EXPECT_TRUE(sii->CheckSharedImageExists(mailbox4));
  EXPECT_EQ(mailbox4, resource.mailbox());
  testing::Mock::VerifyAndClearExpectations(gl_);

  // Reset to initial size. The exported resource has to stay alive, but the
  // current back buffer must be destroyed and a new one with the right size
  // must be created.
  EXPECT_CALL(*gl_, CreateAndTexStorage2DSharedImageCHROMIUMMock(_)).Times(1);
  drawing_buffer_->Resize(initial_size);
  VerifyStateWasRestored();
  gpu::Mailbox mailbox5 = gl_->last_imported_shared_image();
  EXPECT_EQ(2u, sii->shared_image_count());
  EXPECT_FALSE(sii->CheckSharedImageExists(mailbox3));
  EXPECT_TRUE(sii->CheckSharedImageExists(mailbox4));
  EXPECT_TRUE(sii->CheckSharedImageExists(mailbox5));
  testing::Mock::VerifyAndClearExpectations(gl_);

  // Return the exported resource. Now it will be destroyed too.
  std::move(release_callback).Run(gpu::SyncToken(), false /* lostResource */);
  resource = viz::TransferableResource();
  VerifyStateWasRestored();
  EXPECT_EQ(1u, sii->shared_image_count());
  EXPECT_FALSE(sii->CheckSharedImageExists(mailbox3));
  EXPECT_FALSE(sii->CheckSharedImageExists(mailbox4));
  EXPECT_TRUE(sii->CheckSharedImageExists(mailbox5));

  // Prepare another resource and verify that it's the correct size.
  EXPECT_CALL(*gl_, CreateAndTexStorage2DSharedImageCHROMIUMMock(_)).Times(1);
  EXPECT_TRUE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource,
                                                           &release_callback));
  EXPECT_EQ(initial_size, sii->MostRecentSize());
  EXPECT_EQ(initial_size, resource.GetSize());
  testing::Mock::VerifyAndClearExpectations(gl_);
  gpu::Mailbox mailbox6 = gl_->last_imported_shared_image();
  EXPECT_EQ(2u, sii->shared_image_count());
  EXPECT_TRUE(sii->CheckSharedImageExists(mailbox5));
  EXPECT_TRUE(sii->CheckSharedImageExists(mailbox6));

  // Prepare one final resource and verify that it's the correct size. We should
  // recycle the previously exported resource and avoid allocating a new
  // SharedImage.
  std::move(release_callback).Run(gpu::SyncToken(), false /* lostResource */);
  EXPECT_TRUE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource,
                                                           &release_callback));
  EXPECT_EQ(initial_size, sii->MostRecentSize());
  EXPECT_EQ(initial_size, resource.GetSize());
  std::move(release_callback).Run(gpu::SyncToken(), false /* lostResource */);
  EXPECT_EQ(2u, sii->shared_image_count());
  EXPECT_TRUE(sii->CheckSharedImageExists(mailbox5));
  EXPECT_TRUE(sii->CheckSharedImageExists(mailbox6));

  drawing_buffer_->BeginDestruction();
  testing::Mock::VerifyAndClearExpectations(sii);
  resource = viz::TransferableResource();
  EXPECT_EQ(0u, sii->shared_image_count());
}

class DepthStencilTrackingGLES2Interface
    : public gpu::gles2::GLES2InterfaceStub {
 public:
  void FramebufferRenderbuffer(GLenum target,
                               GLenum attachment,
                               GLenum renderbuffertarget,
                               GLuint renderbuffer) override {
    switch (attachment) {
      case GL_DEPTH_ATTACHMENT:
        depth_attachment_ = renderbuffer;
        break;
      case GL_STENCIL_ATTACHMENT:
        stencil_attachment_ = renderbuffer;
        break;
      case GL_DEPTH_STENCIL_ATTACHMENT:
        depth_stencil_attachment_ = renderbuffer;
        break;
      default:
        NOTREACHED();
    }
  }

  GLenum CheckFramebufferStatus(GLenum target) override {
    return GL_FRAMEBUFFER_COMPLETE;
  }

  void GetIntegerv(GLenum ptype, GLint* value) override {
    switch (ptype) {
      case GL_MAX_TEXTURE_SIZE:
        *value = 1024;
        return;
    }
  }

  const GLubyte* GetString(GLenum type) override {
    if (type == GL_EXTENSIONS)
      return reinterpret_cast<const GLubyte*>("GL_OES_packed_depth_stencil");
    return reinterpret_cast<const GLubyte*>("");
  }

  void GenRenderbuffers(GLsizei n, GLuint* renderbuffers) override {
    for (GLsizei i = 0; i < n; ++i)
      UNSAFE_TODO(renderbuffers[i]) = next_gen_renderbuffer_id_++;
  }

  GLuint StencilAttachment() const { return stencil_attachment_; }
  GLuint DepthAttachment() const { return depth_attachment_; }
  GLuint DepthStencilAttachment() const { return depth_stencil_attachment_; }
  size_t NumAllocatedRenderBuffer() const {
    return next_gen_renderbuffer_id_ - 1;
  }

 private:
  GLuint next_gen_renderbuffer_id_ = 1;
  GLuint depth_attachment_ = 0;
  GLuint stencil_attachment_ = 0;
  GLuint depth_stencil_attachment_ = 0;
};

struct DepthStencilTestCase {
  DepthStencilTestCase(bool request_stencil,
                       bool request_depth,
                       int expected_render_buffers,
                       const char* const test_case_name)
      : request_stencil(request_stencil),
        request_depth(request_depth),
        expected_render_buffers(expected_render_buffers),
        test_case_name(test_case_name) {}

  bool request_stencil;
  bool request_depth;
  size_t expected_render_buffers;
  const char* const test_case_name;
};

// This tests that, when the packed depth+stencil extension is supported, and
// either depth or stencil is requested, DrawingBuffer always allocates a single
// packed renderbuffer and properly computes the actual context attributes as
// defined by WebGL. We always allocate a packed buffer in this case since many
// desktop OpenGL drivers that support this extension do not consider a
// framebuffer with only a depth or a stencil buffer attached to be complete.
TEST_F(DrawingBufferTest, packedDepthStencilSupported) {
  auto cases = std::to_array<DepthStencilTestCase>({
      DepthStencilTestCase(false, false, 0, "neither"),
      DepthStencilTestCase(true, false, 1, "stencil only"),
      DepthStencilTestCase(false, true, 1, "depth only"),
      DepthStencilTestCase(true, true, 1, "both"),
  });

  for (size_t i = 0; i < std::size(cases); i++) {
    SCOPED_TRACE(cases[i].test_case_name);
    auto gl = std::make_unique<DepthStencilTrackingGLES2Interface>();
    DepthStencilTrackingGLES2Interface* tracking_gl = gl.get();
    auto provider =
        std::make_unique<WebGraphicsContext3DProviderForTests>(std::move(gl));
    DrawingBuffer::PreserveDrawingBuffer preserve = DrawingBuffer::kPreserve;

    Platform::WebGLContextInfo context_info;
    context_info.using_gpu_compositing = true;
    bool premultiplied_alpha = false;
    bool want_alpha_channel = true;
    bool want_depth_buffer = cases[i].request_depth;
    bool want_stencil_buffer = cases[i].request_stencil;
    bool want_antialiasing = false;
    bool desynchronized = false;
    scoped_refptr<DrawingBuffer> drawing_buffer = DrawingBuffer::Create(
        std::move(provider), context_info, nullptr, gfx::Size(10, 10),
        premultiplied_alpha, want_alpha_channel, want_depth_buffer,
        want_stencil_buffer, want_antialiasing, desynchronized, preserve,
        Platform::kWebGL1ContextType, PredefinedColorSpace::kSRGB,
        gfx::HDRMetadata(), gl::GpuPreference::kHighPerformance);

    // When we request a depth or a stencil buffer, we will get both.
    EXPECT_EQ(cases[i].request_depth || cases[i].request_stencil,
              drawing_buffer->HasDepthBuffer());
    EXPECT_EQ(cases[i].request_depth || cases[i].request_stencil,
              drawing_buffer->HasStencilBuffer());
    EXPECT_EQ(cases[i].expected_render_buffers,
              tracking_gl->NumAllocatedRenderBuffer());
    if (cases[i].request_depth || cases[i].request_stencil) {
      EXPECT_NE(0u, tracking_gl->DepthStencilAttachment());
      EXPECT_EQ(0u, tracking_gl->DepthAttachment());
      EXPECT_EQ(0u, tracking_gl->StencilAttachment());
    } else {
      EXPECT_EQ(0u, tracking_gl->DepthStencilAttachment());
      EXPECT_EQ(0u, tracking_gl->DepthAttachment());
      EXPECT_EQ(0u, tracking_gl->StencilAttachment());
    }

    drawing_buffer->Resize(gfx::Size(10, 20));
    EXPECT_EQ(cases[i].request_depth || cases[i].request_stencil,
              drawing_buffer->HasDepthBuffer());
    EXPECT_EQ(cases[i].request_depth || cases[i].request_stencil,
              drawing_buffer->HasStencilBuffer());
    EXPECT_EQ(cases[i].expected_render_buffers,
              tracking_gl->NumAllocatedRenderBuffer());
    if (cases[i].request_depth || cases[i].request_stencil) {
      EXPECT_NE(0u, tracking_gl->DepthStencilAttachment());
      EXPECT_EQ(0u, tracking_gl->DepthAttachment());
      EXPECT_EQ(0u, tracking_gl->StencilAttachment());
    } else {
      EXPECT_EQ(0u, tracking_gl->DepthStencilAttachment());
      EXPECT_EQ(0u, tracking_gl->DepthAttachment());
      EXPECT_EQ(0u, tracking_gl->StencilAttachment());
    }

    drawing_buffer->BeginDestruction();
  }
  drawing_buffer_->BeginDestruction();
}

TEST_F(DrawingBufferTest, VerifySetIsHiddenProperlyAffectsMailboxes) {
  GLES2InterfaceForTests* gl_ = drawing_buffer_->ContextGLForTests();
  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;

  // Produce resources.
  EXPECT_FALSE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource,
                                                           &release_callback));

  gpu::SyncToken wait_sync_token;
  gl_->GenSyncTokenCHROMIUM(wait_sync_token.GetData());
  drawing_buffer_->SetIsInHiddenPage(true);
  // m_drawingBuffer deletes resource immediately when hidden.
  EXPECT_CALL(*gl_, WaitSyncTokenCHROMIUMMock(SyncTokenEq(wait_sync_token)))
      .Times(0);
  std::move(release_callback).Run(wait_sync_token, false /* lostResource */);
  testing::Mock::VerifyAndClearExpectations(gl_);

  drawing_buffer_->BeginDestruction();
}

TEST_F(DrawingBufferTest,
       VerifyTooBigDrawingBufferExceedingV8MaxSizeFailsToCreate) {
  constexpr size_t kBytesPerPixel = 4;
  constexpr size_t kMaxSize = v8::TypedArray::kMaxByteLength / kBytesPerPixel;

  // Statically compute a width and height such that the product is above
  // kMaxSize.
  constexpr int kWidth = 1 << 30;
  constexpr int kHeight = (kMaxSize / kWidth) + 1;
  static_assert(size_t{kWidth} * (kHeight - 1) <= kMaxSize);
  static_assert(size_t{kWidth} * kHeight > kMaxSize);

  gfx::Size too_big_size(kWidth, kHeight);
  Platform::WebGLContextInfo context_info;
  context_info.using_gpu_compositing = true;
  scoped_refptr<DrawingBuffer> too_big_drawing_buffer = DrawingBuffer::Create(
      nullptr, context_info, nullptr, too_big_size, false, false, false, false,
      false,
      /*desynchronized=*/false, DrawingBuffer::kDiscard,
      Platform::kWebGL1ContextType, PredefinedColorSpace::kSRGB,
      gfx::HDRMetadata(), gl::GpuPreference::kHighPerformance);
  EXPECT_EQ(too_big_drawing_buffer, nullptr);
  drawing_buffer_->BeginDestruction();
}

TEST_F(DrawingBufferTest, VerifyLowLatencyRenderingIsNotSetByDefault) {
  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;

  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource,
                                                           &release_callback));
  EXPECT_FALSE(resource.shared_image()->usage().Has(
      gpu::SHARED_IMAGE_USAGE_CONCURRENT_READ_WRITE));

  drawing_buffer_->BeginDestruction();
}

TEST_F(
    DrawingBufferTest,
    VerifyLowLatencyRenderingIsSetWhenDesynchronizedIsTrueAndLowLatencyUsageIsSupportedForWebGL) {
  ScopedCanvasUtils scoped_canvas_utils;
  SetLowLatencyUsageSupportedForWebGLForTesting(true);

  gfx::Size initial_size(kInitialWidth, kInitialHeight);
  auto gl = std::make_unique<GLES2InterfaceForTests>();
  auto provider =
      std::make_unique<WebGraphicsContext3DProviderForTests>(std::move(gl));
  GLES2InterfaceForTests* gl_ =
      static_cast<GLES2InterfaceForTests*>(provider->ContextGL());

  Platform::WebGLContextInfo context_info;
  context_info.using_gpu_compositing = true;

  scoped_refptr<DrawingBufferForTests> drawing_buffer =
      DrawingBufferForTests::Create(
          std::move(provider),
          /*shared_image_interface_provider_for_sw=*/nullptr, context_info,
          gl_, initial_size, DrawingBuffer::kPreserve, kDisableMultisampling,
          /*desynchronized=*/true);

  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;

  EXPECT_TRUE(drawing_buffer->PrepareTransferableResource(&resource,
                                                          &release_callback));
  EXPECT_TRUE(resource.shared_image()->usage().Has(
      gpu::SHARED_IMAGE_USAGE_CONCURRENT_READ_WRITE));

  drawing_buffer->BeginDestruction();
  drawing_buffer_->BeginDestruction();
  testing::Mock::VerifyAndClearExpectations(gl_);
}

class DrawingBufferDiscardBackBufferTestBase : public testing::Test {
 protected:
  explicit DrawingBufferDiscardBackBufferTestBase(bool enable_feature)
      : feature_list_(
            enable_feature
                ? std::vector<
                      base::test::FeatureRef>{blink::features::
                                                  kWebGLDiscardBackBuffer}
                : std::vector<base::test::FeatureRef>{},
            enable_feature ? std::vector<base::test::FeatureRef>{}
                           : std::vector<base::test::FeatureRef>{
                                 blink::features::kWebGLDiscardBackBuffer}) {}

  void SetupDrawingBuffer(DrawingBuffer::PreserveDrawingBuffer preserve_mode =
                              DrawingBuffer::kDiscard) {
    if (drawing_buffer_) {
      TearDown();
    }
    test_context_provider_ = viz::TestContextProvider::CreateRaster();
    InitializeSharedGpuContext(test_context_provider_.get());

    gfx::Size initial_size(kInitialWidth, kInitialHeight);
    auto gl = std::make_unique<testing::NiceMock<GLES2InterfaceForTests>>();
    auto provider =
        std::make_unique<WebGraphicsContext3DProviderForTests>(std::move(gl));
    GLES2InterfaceForTests* gl_ptr =
        static_cast<GLES2InterfaceForTests*>(provider->ContextGL());
    Platform::WebGLContextInfo context_info;
    context_info.using_gpu_compositing = true;
    drawing_buffer_ = DrawingBufferForTests::Create(
        std::move(provider),
        /*shared_image_interface_provider_for_sw=*/nullptr, context_info,
        gl_ptr, initial_size, preserve_mode, kDisableMultisampling);
    ASSERT_NE(drawing_buffer_, nullptr);

    // Present once to clear contents_changed_ and perform initial allocation.
    viz::TransferableResource resource;
    drawing_buffer_->PrepareTransferableResource(&resource, &release_callback_);
  }

  void TearDown() override {
    if (release_callback_) {
      std::move(release_callback_)
          .Run(gpu::SyncToken(), false /* lostResource */);
    }
    if (drawing_buffer_) {
      drawing_buffer_->BeginDestruction();
    }
    SharedGpuContext::Reset();
  }

  // Before the task environment because it does not support getting destructed
  // concurrently to base::Feature accesses.
  base::test::ScopedFeatureList feature_list_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> platform_;
  scoped_refptr<viz::TestContextProvider> test_context_provider_;
  scoped_refptr<DrawingBufferForTests> drawing_buffer_;
  viz::ReleaseCallback release_callback_;
};

class DrawingBufferDiscardBackBufferTest
    : public DrawingBufferDiscardBackBufferTestBase {
 public:
  DrawingBufferDiscardBackBufferTest()
      : DrawingBufferDiscardBackBufferTestBase(/*enable_feature=*/true) {}
};

class DrawingBufferDiscardBackBufferDisabledTest
    : public DrawingBufferDiscardBackBufferTestBase {
 public:
  DrawingBufferDiscardBackBufferDisabledTest()
      : DrawingBufferDiscardBackBufferTestBase(/*enable_feature=*/false) {}
};

TEST_F(DrawingBufferDiscardBackBufferDisabledTest, Disabled) {
  SetupDrawingBuffer(DrawingBuffer::kDiscard);

  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());
  drawing_buffer_->SetIsInHiddenPage(true);
  // Should not discard back buffer when the feature is disabled.
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());
}

TEST_F(DrawingBufferDiscardBackBufferTest, Enabled) {
  SetupDrawingBuffer(DrawingBuffer::kDiscard);

  drawing_buffer_->SetIsInHiddenPage(false);
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());
  drawing_buffer_->SetIsInHiddenPage(true);
  EXPECT_FALSE(drawing_buffer_->HasBackColorBufferForTesting());
  drawing_buffer_->SetIsInHiddenPage(false);
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());
}

// Back buffer contains unpresented content (contents_changed_ is true).
TEST_F(DrawingBufferDiscardBackBufferTest,
       FeatureEnabledNoDiscardWithUnpresentedContent) {
  SetupDrawingBuffer(DrawingBuffer::kDiscard);

  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());
  drawing_buffer_->MarkContentsChanged();
  drawing_buffer_->SetIsInHiddenPage(true);
  // Should not discard back buffer because it has unpresented contents.
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());
}

TEST_F(DrawingBufferDiscardBackBufferTest, FeatureEnabledPreserveNoDiscard) {
  SetupDrawingBuffer(DrawingBuffer::kPreserve);

  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());
  drawing_buffer_->SetIsInHiddenPage(true);
  // Should not discard back buffer when preserveDrawingBuffer is kPreserve.
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());
}

TEST_F(DrawingBufferDiscardBackBufferTest, BackgroundDrawReallocation) {
  SetupDrawingBuffer(DrawingBuffer::kDiscard);

  drawing_buffer_->SetIsInHiddenPage(false);
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());

  drawing_buffer_->SetIsInHiddenPage(true);
  EXPECT_FALSE(drawing_buffer_->HasBackColorBufferForTesting());

  // All draw calls are preceded with a buffer clear, which calls
  // EnsureBackColorBuffer(). Simulate the clear call.
  EXPECT_TRUE(drawing_buffer_->EnsureBuffers());
  // Draw calls then call MarkContentsChanged(). Ordering is enforced with a
  // CHECK().
  drawing_buffer_->MarkContentsChanged();

  // The back buffer should be successfully recreated to support drawing in the
  // background.
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());
}

TEST_F(DrawingBufferDiscardBackBufferTest, BackgroundBindReallocation) {
  SetupDrawingBuffer(DrawingBuffer::kDiscard);

  drawing_buffer_->SetIsInHiddenPage(false);
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());

  drawing_buffer_->SetIsInHiddenPage(true);
  EXPECT_FALSE(drawing_buffer_->HasBackColorBufferForTesting());

  // Calling Bind() simulates binding the default framebuffer in the background.
  drawing_buffer_->Bind(GL_FRAMEBUFFER);

  // The back buffer should be successfully recreated to support BindFramebuffer
  // fallbacks.
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());
}

TEST_F(DrawingBufferDiscardBackBufferTest, BackgroundResizeReallocation) {
  SetupDrawingBuffer(DrawingBuffer::kDiscard);

  drawing_buffer_->SetIsInHiddenPage(false);
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());

  drawing_buffer_->SetIsInHiddenPage(true);
  EXPECT_FALSE(drawing_buffer_->HasBackColorBufferForTesting());

  // Resizing the drawing buffer while in background should reallocate
  // the back color buffer and reset the discarded state so that
  // MarkContentsChanged does not crash.
  drawing_buffer_->Resize(gfx::Size(kInitialWidth + 10, kInitialHeight + 10));
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());

  drawing_buffer_->MarkContentsChanged();
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());
}

TEST_F(DrawingBufferDiscardBackBufferTest, BackgroundNoopResizeReallocation) {
  SetupDrawingBuffer(DrawingBuffer::kDiscard);

  drawing_buffer_->SetIsInHiddenPage(false);
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());

  drawing_buffer_->SetIsInHiddenPage(true);
  EXPECT_FALSE(drawing_buffer_->HasBackColorBufferForTesting());

  // Resizing with identical dimensions reallocates the back buffer if it
  // was discarded, allowing MarkContentsChanged() to proceed without asserting.
  drawing_buffer_->Resize(gfx::Size(kInitialWidth, kInitialHeight));
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());

  drawing_buffer_->MarkContentsChanged();
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());
}

TEST_F(DrawingBufferDiscardBackBufferTest,
       BackgroundSetColorSpaceReallocation) {
  SetupDrawingBuffer(DrawingBuffer::kDiscard);

  drawing_buffer_->SetIsInHiddenPage(false);
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());

  drawing_buffer_->SetIsInHiddenPage(true);
  EXPECT_FALSE(drawing_buffer_->HasBackColorBufferForTesting());

  // Changing color space while in background should reallocate the back color
  // buffer and reset the discarded state so that MarkContentsChanged does not
  // crash.
  drawing_buffer_->SetColorSpace(PredefinedColorSpace::kP3);
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());

  drawing_buffer_->MarkContentsChanged();
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());
}

TEST_F(DrawingBufferDiscardBackBufferTest,
       BackgroundSetHdrMetadataReallocation) {
  SetupDrawingBuffer(DrawingBuffer::kDiscard);

  drawing_buffer_->SetIsInHiddenPage(false);
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());

  drawing_buffer_->SetIsInHiddenPage(true);
  EXPECT_FALSE(drawing_buffer_->HasBackColorBufferForTesting());

  // Changing HDR metadata while in background should reallocate the back color
  // buffer and reset the discarded state so that MarkContentsChanged does not
  // crash.
  gfx::HDRMetadata hdr_metadata;
  hdr_metadata.SetExtendedRangeWithHeadroom(1.f);
  drawing_buffer_->SetHdrMetadata(hdr_metadata);
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());

  drawing_buffer_->MarkContentsChanged();
  EXPECT_TRUE(drawing_buffer_->HasBackColorBufferForTesting());
}

TEST_F(DrawingBufferDiscardBackBufferTest,
       EnsureBuffersFailureLosesContextAndGuardsPendingState) {
  SetupDrawingBuffer(DrawingBuffer::kDiscard);
  drawing_buffer_->SetIsInHiddenPage(true);
  EXPECT_FALSE(drawing_buffer_->HasBackColorBufferForTesting());

  GLES2InterfaceForTests* gl = drawing_buffer_->ContextGLForTests();
  const GLuint user_fbo = 999;
  gl->BindFramebuffer(GL_FRAMEBUFFER, user_fbo);
  drawing_buffer_->SharedImageInterfaceForTests()->SetFailSharedImageCreation(
      true);

  EXPECT_FALSE(drawing_buffer_->Bind(GL_FRAMEBUFFER));
  EXPECT_EQ(1, gl->ForceLostContextCount());
  EXPECT_FALSE(drawing_buffer_->HasBackColorBufferForTesting());
  // Bind() must still unbind `user_fbo` and bind DrawingBuffer's default FBO.
  GLint bound_fbo = 0;
  gl->GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &bound_fbo);
  EXPECT_NE(0, bound_fbo);
  EXPECT_NE(static_cast<GLint>(user_fbo), bound_fbo);

  // Subsequent operations while `context_loss_pending_` is set must fail
  // gracefully without crashing or posting duplicate context losses.
  gl->BindFramebuffer(GL_FRAMEBUFFER, user_fbo);
  EXPECT_FALSE(drawing_buffer_->Bind(GL_FRAMEBUFFER));
  gl->GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &bound_fbo);
  EXPECT_NE(static_cast<GLint>(user_fbo), bound_fbo);
  EXPECT_FALSE(drawing_buffer_->MarkContentsChanged());
  EXPECT_FALSE(drawing_buffer_->Resize(gfx::Size(200, 200)));
  drawing_buffer_->SetColorSpace(PredefinedColorSpace::kP3);
  gfx::HDRMetadata hdr_metadata;
  hdr_metadata.SetExtendedRangeWithHeadroom(1.f);
  drawing_buffer_->SetHdrMetadata(hdr_metadata);
  EXPECT_FALSE(drawing_buffer_->ResolveAndBindForReadAndDraw());
  EXPECT_EQ(nullptr, drawing_buffer_->GetRGBAUnacceleratedStaticBitmapImage(
                         kBackBuffer));
  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;
  EXPECT_FALSE(drawing_buffer_->PrepareTransferableResource(&resource,
                                                            &release_callback));
  drawing_buffer_->SetIsInHiddenPage(false);
  drawing_buffer_->SetIsInHiddenPage(true);
  EXPECT_EQ(1, gl->ForceLostContextCount());

  // Also verify incomplete FBO after async client SharedImage creation discards
  // `back_color_buffer_` and forces context loss.
  SetupDrawingBuffer(DrawingBuffer::kDiscard);
  drawing_buffer_->SetIsInHiddenPage(true);
  drawing_buffer_->ContextGLForTests()->SetFramebufferStatus(0);
  EXPECT_FALSE(drawing_buffer_->EnsureBuffers());
  EXPECT_EQ(1, drawing_buffer_->ContextGLForTests()->ForceLostContextCount());
  EXPECT_FALSE(drawing_buffer_->HasBackColorBufferForTesting());
}

class DrawingBufferDeleteBuffersInBackgroundTestBase : public testing::Test {
 protected:
  explicit DrawingBufferDeleteBuffersInBackgroundTestBase(
      bool enable_feature,
      bool enable_discard_back_buffer = false)
      : feature_list_(
            EnabledFeatures(enable_feature, enable_discard_back_buffer),
            enable_feature
                ? std::vector<base::test::FeatureRef>{}
                : std::vector<base::test::FeatureRef>{
                      ::features::kWebGLDeleteBuffersInBackground}) {}

  static std::vector<base::test::FeatureRef> EnabledFeatures(
      bool enable_feature,
      bool enable_discard_back_buffer) {
    std::vector<base::test::FeatureRef> features;
    if (enable_feature) {
      features.push_back(::features::kWebGLDeleteBuffersInBackground);
    }
    if (enable_discard_back_buffer) {
      features.push_back(blink::features::kWebGLDiscardBackBuffer);
    }
    return features;
  }

  void SetupDrawingBuffer(
      UseMultisampling use_multisampling,
      bool want_depth,
      bool want_stencil,
      DrawingBuffer::PreserveDrawingBuffer preserve = DrawingBuffer::kDiscard) {
    if (drawing_buffer_) {
      TearDown();
    }
    test_context_provider_ = viz::TestContextProvider::CreateRaster();
    InitializeSharedGpuContext(test_context_provider_.get());

    gfx::Size initial_size(kInitialWidth, kInitialHeight);
    auto gl = std::make_unique<testing::NiceMock<GLES2InterfaceForTests>>();
    auto provider =
        std::make_unique<WebGraphicsContext3DProviderForTests>(std::move(gl));
    GLES2InterfaceForTests* gl_ptr =
        static_cast<GLES2InterfaceForTests*>(provider->ContextGL());
    Platform::WebGLContextInfo context_info;
    context_info.using_gpu_compositing = true;
    drawing_buffer_ = DrawingBufferForTests::Create(
        std::move(provider),
        /*shared_image_interface_provider_for_sw=*/nullptr, context_info,
        gl_ptr, initial_size, preserve, use_multisampling,
        /*desynchronized=*/false, want_depth, want_stencil);
    ASSERT_NE(drawing_buffer_, nullptr);

    // Present once to clear contents_changed_ and perform initial allocation.
    viz::TransferableResource resource;
    drawing_buffer_->PrepareTransferableResource(&resource, &release_callback_);
  }

  void TearDown() override {
    if (release_callback_) {
      std::move(release_callback_)
          .Run(gpu::SyncToken(), false /* lostResource */);
    }
    if (drawing_buffer_) {
      drawing_buffer_->BeginDestruction();
    }
    SharedGpuContext::Reset();
  }

  // Before the task environment because it does not support getting destructed
  // concurrently to base::Feature accesses.
  base::test::ScopedFeatureList feature_list_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> platform_;
  scoped_refptr<viz::TestContextProvider> test_context_provider_;
  scoped_refptr<DrawingBufferForTests> drawing_buffer_;
  viz::ReleaseCallback release_callback_;
};

class DrawingBufferDeleteBuffersInBackgroundTest
    : public DrawingBufferDeleteBuffersInBackgroundTestBase {
 public:
  DrawingBufferDeleteBuffersInBackgroundTest()
      : DrawingBufferDeleteBuffersInBackgroundTestBase(
            /*enable_feature=*/true) {}
};

class DrawingBufferDeleteBuffersInBackgroundDisabledTest
    : public DrawingBufferDeleteBuffersInBackgroundTestBase {
 public:
  DrawingBufferDeleteBuffersInBackgroundDisabledTest()
      : DrawingBufferDeleteBuffersInBackgroundTestBase(
            /*enable_feature=*/false) {}
};

class DrawingBufferDeleteAndDiscardBuffersInBackgroundTest
    : public DrawingBufferDeleteBuffersInBackgroundTestBase {
 public:
  DrawingBufferDeleteAndDiscardBuffersInBackgroundTest()
      : DrawingBufferDeleteBuffersInBackgroundTestBase(
            /*enable_feature=*/true,
            /*enable_discard_back_buffer=*/true) {}
};

TEST_F(DrawingBufferDeleteBuffersInBackgroundDisabledTest, FeatureDisabled) {
  SetupDrawingBuffer(kEnableMultisampling, /*want_depth=*/true,
                     /*want_stencil=*/true);

  EXPECT_TRUE(drawing_buffer_->HasMultisampleRenderbufferForTesting());
  EXPECT_TRUE(drawing_buffer_->HasDepthStencilBufferForTesting());

  drawing_buffer_->SetIsInHiddenPage(true);
  // Should not delete buffers when feature is disabled.
  EXPECT_TRUE(drawing_buffer_->HasMultisampleRenderbufferForTesting());
  EXPECT_TRUE(drawing_buffer_->HasDepthStencilBufferForTesting());
}

TEST_F(DrawingBufferDeleteBuffersInBackgroundTest,
       FeatureEnabledDeleteAndRestore) {
  SetupDrawingBuffer(kEnableMultisampling, /*want_depth=*/true,
                     /*want_stencil=*/true);

  EXPECT_TRUE(drawing_buffer_->HasMultisampleRenderbufferForTesting());
  EXPECT_TRUE(drawing_buffer_->HasDepthStencilBufferForTesting());

  drawing_buffer_->SetIsInHiddenPage(true);
  // Should delete buffers in background.
  EXPECT_FALSE(drawing_buffer_->HasMultisampleRenderbufferForTesting());
  EXPECT_FALSE(drawing_buffer_->HasDepthStencilBufferForTesting());

  drawing_buffer_->SetIsInHiddenPage(false);
  // Buffers are reallocated.
  EXPECT_TRUE(drawing_buffer_->HasMultisampleRenderbufferForTesting());
  EXPECT_TRUE(drawing_buffer_->HasDepthStencilBufferForTesting());
}

TEST_F(DrawingBufferDeleteBuffersInBackgroundTest, BackgroundBindReallocation) {
  SetupDrawingBuffer(kEnableMultisampling, /*want_depth=*/true,
                     /*want_stencil=*/true);

  EXPECT_TRUE(drawing_buffer_->HasMultisampleRenderbufferForTesting());
  EXPECT_TRUE(drawing_buffer_->HasDepthStencilBufferForTesting());

  drawing_buffer_->SetIsInHiddenPage(true);
  EXPECT_FALSE(drawing_buffer_->HasMultisampleRenderbufferForTesting());
  EXPECT_FALSE(drawing_buffer_->HasDepthStencilBufferForTesting());

  // BInd() leads to buffer reallocation.
  drawing_buffer_->Bind(GL_FRAMEBUFFER);

  EXPECT_TRUE(drawing_buffer_->HasMultisampleRenderbufferForTesting());
  EXPECT_TRUE(drawing_buffer_->HasDepthStencilBufferForTesting());
}

TEST_F(DrawingBufferDeleteBuffersInBackgroundTest,
       FeatureEnabledPreserveNoDiscard) {
  SetupDrawingBuffer(kEnableMultisampling, /*want_depth=*/true,
                     /*want_stencil=*/true, DrawingBuffer::kPreserve);

  EXPECT_TRUE(drawing_buffer_->HasMultisampleRenderbufferForTesting());
  EXPECT_TRUE(drawing_buffer_->HasDepthStencilBufferForTesting());

  drawing_buffer_->SetIsInHiddenPage(true);
  // Should not delete buffers in background when preserve mode is kPreserve.
  EXPECT_TRUE(drawing_buffer_->HasMultisampleRenderbufferForTesting());
  EXPECT_TRUE(drawing_buffer_->HasDepthStencilBufferForTesting());
}

TEST_F(DrawingBufferDeleteBuffersInBackgroundTest,
       FeatureEnabledNoDiscardWithUnresolvedContent) {
  SetupDrawingBuffer(kEnableMultisampling, /*want_depth=*/true,
                     /*want_stencil=*/true);

  EXPECT_TRUE(drawing_buffer_->HasMultisampleRenderbufferForTesting());
  EXPECT_TRUE(drawing_buffer_->HasDepthStencilBufferForTesting());

  // Mark contents changed (unresolved draw commands)
  drawing_buffer_->MarkContentsChanged();

  drawing_buffer_->SetIsInHiddenPage(true);
  // Should not delete buffers in background because there is unresolved
  // content.
  EXPECT_TRUE(drawing_buffer_->HasMultisampleRenderbufferForTesting());
  EXPECT_TRUE(drawing_buffer_->HasDepthStencilBufferForTesting());
}

TEST_F(DrawingBufferDeleteBuffersInBackgroundTest,
       EnsureBuffersFailuresLoseContextAndCleanUp) {
  auto expect_failed_restore_loses_context = [&]() {
    EXPECT_EQ(1, drawing_buffer_->ContextGLForTests()->ForceLostContextCount());
    EXPECT_FALSE(drawing_buffer_->HasMultisampleRenderbufferForTesting());
    EXPECT_FALSE(drawing_buffer_->HasDepthStencilBufferForTesting());
    EXPECT_FALSE(drawing_buffer_->ResolveAndBindForReadAndDraw());
  };

  // 1. Non-multisampled depth/stencil incomplete FBO on foregrounding.
  SetupDrawingBuffer(kDisableMultisampling, /*want_depth=*/true,
                     /*want_stencil=*/true);
  drawing_buffer_->SetIsInHiddenPage(true);
  drawing_buffer_->ContextGLForTests()->SetFramebufferStatus(0);
  drawing_buffer_->SetIsInHiddenPage(false);
  expect_failed_restore_loses_context();

  // 2. Multisample FBO incomplete (`fail_on_nth_call=1`) and read FBO
  // incomplete (`fail_on_nth_call=2`).
  for (int fail_call : {1, 2}) {
    SetupDrawingBuffer(kEnableMultisampling, /*want_depth=*/true,
                       /*want_stencil=*/true);
    drawing_buffer_->SetIsInHiddenPage(true);
    drawing_buffer_->ContextGLForTests()->SetFramebufferStatus(
        GL_FRAMEBUFFER_UNSUPPORTED, fail_call);
    EXPECT_FALSE(fail_call == 1
                     ? drawing_buffer_->Bind(GL_FRAMEBUFFER)
                     : drawing_buffer_->ClearFramebuffers(GL_COLOR_BUFFER_BIT));
    expect_failed_restore_loses_context();
  }
}

// MSAA GL_OUT_OF_MEMORY after EnsureBackColorBuffer() succeeds must also roll
// back the newly reallocated `back_color_buffer_`.
TEST_F(DrawingBufferDeleteAndDiscardBuffersInBackgroundTest,
       MultisampleFailureRollsBackReallocatedBackBuffer) {
  SetupDrawingBuffer(kEnableMultisampling, /*want_depth=*/true,
                     /*want_stencil=*/true);
  drawing_buffer_->SetIsInHiddenPage(true);
  EXPECT_FALSE(drawing_buffer_->HasBackColorBufferForTesting());
  drawing_buffer_->ContextGLForTests()->SetNextGLError(GL_OUT_OF_MEMORY);
  EXPECT_FALSE(drawing_buffer_->EnsureBuffers());
  EXPECT_FALSE(drawing_buffer_->HasBackColorBufferForTesting());
  EXPECT_EQ(1, drawing_buffer_->ContextGLForTests()->ForceLostContextCount());
  EXPECT_FALSE(drawing_buffer_->HasMultisampleRenderbufferForTesting());
  EXPECT_FALSE(drawing_buffer_->HasDepthStencilBufferForTesting());
  EXPECT_FALSE(drawing_buffer_->ResolveAndBindForReadAndDraw());
}

TEST_F(DrawingBufferTest, SoftwareCompositorResourceRecycling) {
  // Create a software SII provider.
  auto sw_sii = base::MakeRefCounted<gpu::TestSharedImageInterface>();
  auto sw_sii_provider =
      std::make_unique<TestWebGraphicsSharedImageInterfaceProvider>(sw_sii);

  // Re-initialize drawing buffer with GPU compositing disabled.
  drawing_buffer_->BeginDestruction();

  Platform::WebGLContextInfo context_info;
  context_info.using_gpu_compositing = false;

  auto gl = std::make_unique<GLES2InterfaceForTests>();
  auto provider =
      std::make_unique<WebGraphicsContext3DProviderForTests>(std::move(gl));
  GLES2InterfaceForTests* gl_ptr =
      static_cast<GLES2InterfaceForTests*>(provider->ContextGL());

  gfx::Size initial_size(kInitialWidth, kInitialHeight);
  drawing_buffer_ = DrawingBufferForTests::Create(
      std::move(provider), std::move(sw_sii_provider), context_info, gl_ptr,
      initial_size, DrawingBuffer::kPreserve, kDisableMultisampling);
  ASSERT_NE(drawing_buffer_, nullptr);

  viz::TransferableResource resource1;
  viz::ReleaseCallback release_callback1;

  // Prepare a transferable resource for software compositor.
  EXPECT_FALSE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource1,
                                                           &release_callback1));
  EXPECT_EQ(1u, sw_sii->shared_image_count());
  EXPECT_EQ(0, drawing_buffer_->RecycledSoftwareResourceCount());

  // Return the resource from the compositor; it should be recycled into the
  // pool.
  std::move(release_callback1).Run(gpu::SyncToken(), false /* lost_resource */);
  EXPECT_EQ(1, drawing_buffer_->RecycledSoftwareResourceCount());
  EXPECT_EQ(1u, sw_sii->shared_image_count());

  // Next frame should reuse the recycled software resource without allocating a
  // new one.
  viz::TransferableResource resource2;
  viz::ReleaseCallback release_callback2;
  EXPECT_TRUE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource2,
                                                           &release_callback2));
  EXPECT_EQ(0, drawing_buffer_->RecycledSoftwareResourceCount());
  EXPECT_EQ(1u, sw_sii->shared_image_count());
  EXPECT_EQ(resource1.mailbox(), resource2.mailbox());

  // Replace software SII provider while resource2 is still in flight,
  // which invalidates the previous pool.
  auto sw_sii2 = base::MakeRefCounted<gpu::TestSharedImageInterface>();
  auto sw_sii_provider2 =
      std::make_unique<TestWebGraphicsSharedImageInterfaceProvider>(sw_sii2);
  drawing_buffer_->SetSharedImageInterfaceProviderForSoftwareRenderingTest(
      std::move(sw_sii_provider2));

  // Prepare a resource with the new provider.
  viz::TransferableResource resource3;
  viz::ReleaseCallback release_callback3;
  EXPECT_TRUE(drawing_buffer_->MarkContentsChanged());
  EXPECT_TRUE(drawing_buffer_->PrepareTransferableResource(&resource3,
                                                           &release_callback3));
  EXPECT_EQ(1u, sw_sii2->shared_image_count());

  // Returning the resource from the old provider should not crash or be added
  // to the new pool.
  std::move(release_callback2).Run(gpu::SyncToken(), false /* lost_resource */);
  EXPECT_EQ(0, drawing_buffer_->RecycledSoftwareResourceCount());

  // Returning the resource from the current provider should recycle cleanly.
  std::move(release_callback3).Run(gpu::SyncToken(), false /* lost_resource */);
  EXPECT_EQ(1, drawing_buffer_->RecycledSoftwareResourceCount());

  drawing_buffer_->BeginDestruction();
}

TEST_F(DrawingBufferTest, SoftwareCompositorExportCanvasResource) {
  auto sw_sii = base::MakeRefCounted<gpu::TestSharedImageInterface>();
  auto sw_sii_provider =
      std::make_unique<TestWebGraphicsSharedImageInterfaceProvider>(sw_sii);

  drawing_buffer_->BeginDestruction();

  Platform::WebGLContextInfo context_info;
  context_info.using_gpu_compositing = false;

  auto gl = std::make_unique<GLES2InterfaceForTests>();
  auto provider =
      std::make_unique<WebGraphicsContext3DProviderForTests>(std::move(gl));
  GLES2InterfaceForTests* gl_ptr =
      static_cast<GLES2InterfaceForTests*>(provider->ContextGL());

  gfx::Size initial_size(kInitialWidth, kInitialHeight);
  drawing_buffer_ = DrawingBufferForTests::Create(
      std::move(provider), std::move(sw_sii_provider), context_info, gl_ptr,
      initial_size, DrawingBuffer::kPreserve, kDisableMultisampling);
  ASSERT_NE(drawing_buffer_, nullptr);

  EXPECT_FALSE(drawing_buffer_->MarkContentsChanged());
  scoped_refptr<ExportedCanvasResource> exported1 =
      drawing_buffer_->ExportCanvasResource();
  ASSERT_NE(exported1, nullptr);
  EXPECT_EQ(1u, sw_sii->shared_image_count());
  EXPECT_EQ(0, drawing_buffer_->RecycledSoftwareResourceCount());

  // Software DrawingBuffer SharedImages have bottom-left origin; Bitmap()
  // vertically flips rows during its CPU copy to expose top-left orientation,
  // matching the accelerated path.
  scoped_refptr<StaticBitmapImage> bitmap = exported1->Bitmap();
  ASSERT_NE(bitmap, nullptr);
  EXPECT_EQ(ImageOrientationEnum::kOriginTopLeft,
            bitmap->Orientation().Orientation());
  bitmap.reset();

  // Without a new draw, ExportCanvasResource() returns nullptr.
  EXPECT_EQ(nullptr, drawing_buffer_->ExportCanvasResource());

  // Dropping the ExportedCanvasResource recycles the software resource for the
  // next frame without overwriting its creation SyncToken with an empty token.
  const gpu::Mailbox first_mailbox =
      exported1->GetSharedImageForTesting()->mailbox();
  const gpu::SyncToken first_sync_token =
      exported1->PrepareTransferableResource().sync_token();
  ASSERT_TRUE(first_sync_token.HasData());
  exported1.reset();
  EXPECT_EQ(1, drawing_buffer_->RecycledSoftwareResourceCount());

  EXPECT_TRUE(drawing_buffer_->MarkContentsChanged());
  scoped_refptr<ExportedCanvasResource> exported2 =
      drawing_buffer_->ExportCanvasResource();
  ASSERT_NE(exported2, nullptr);
  EXPECT_EQ(1u, sw_sii->shared_image_count());
  EXPECT_EQ(first_mailbox, exported2->GetSharedImageForTesting()->mailbox());
  EXPECT_EQ(first_sync_token,
            exported2->PrepareTransferableResource().sync_token());
  exported2.reset();

  drawing_buffer_->BeginDestruction();
}

TEST_F(DrawingBufferTest, BeginDestructionDetachesCcLayerClient) {
  LayerTreeHostEmbedder layer_tree;
  scoped_refptr<cc::Layer> layer = drawing_buffer_->CcLayer();
  ASSERT_NE(layer, nullptr);
  layer_tree.layer_tree_host()->SetRootLayer(layer);

  EXPECT_TRUE(layer->draws_content());
  EXPECT_TRUE(layer->Update());

  // Mark dirty again, then begin destruction while holding `drawing_buffer_`
  // alive via `scoped_refptr`. The layer must immediately detach its client.
  EXPECT_TRUE(drawing_buffer_->MarkContentsChanged());
  drawing_buffer_->BeginDestruction();

  EXPECT_EQ(nullptr, drawing_buffer_->client());
  EXPECT_EQ(nullptr, drawing_buffer_->CcLayer());
  EXPECT_FALSE(layer->draws_content());
  EXPECT_FALSE(layer->Update());
}

TEST_F(DrawingBufferTest, ExportCanvasResourceForceExport) {
  EXPECT_FALSE(drawing_buffer_->MarkContentsChanged());
  scoped_refptr<ExportedCanvasResource> exported1 =
      drawing_buffer_->ExportCanvasResource();
  ASSERT_NE(exported1, nullptr);
  exported1.reset();

  // Without a new draw, ExportCanvasResource() returns nullptr by default, but
  // exports the current back buffer when `force_export` is true.
  EXPECT_EQ(nullptr, drawing_buffer_->ExportCanvasResource());
  scoped_refptr<ExportedCanvasResource> exported2 =
      drawing_buffer_->ExportCanvasResource(/*force_export=*/true);
  ASSERT_NE(exported2, nullptr);
  exported2.reset();

  drawing_buffer_->BeginDestruction();
}

class DrawingBufferAsyncTeardownTest
    : public DrawingBufferTestMultisample,
      public testing::WithParamInterface<bool> {};

TEST_P(DrawingBufferAsyncTeardownTest, BeginDestructionGLDeletes) {
  const bool is_async_teardown_enabled = GetParam();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatureState(
      ::features::kAsyncWebGLCommandBufferTeardown, is_async_teardown_enabled);

  GLES2InterfaceForTests* gl_ = drawing_buffer_->ContextGLForTests();
  gl_->ResetDeleteCounts();
  drawing_buffer_->BeginDestruction();

  if (is_async_teardown_enabled) {
    // FBO and renderbuffer deletes in BeginDestruction() are skipped; any
    // DeleteTextures call comes from ColorBuffer's SharedImageTexture teardown.
    EXPECT_EQ(0, gl_->DeletedFramebuffersCount());
    EXPECT_EQ(0, gl_->DeletedRenderbuffersCount());
  } else {
    EXPECT_GT(gl_->DeletedFramebuffersCount(), 0);
    EXPECT_GT(gl_->DeletedRenderbuffersCount(), 0);
  }
}

INSTANTIATE_TEST_SUITE_P(All, DrawingBufferAsyncTeardownTest, testing::Bool());

}  // namespace blink
