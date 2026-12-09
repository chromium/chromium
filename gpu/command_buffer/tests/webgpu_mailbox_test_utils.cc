// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/tests/webgpu_mailbox_test_utils.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "components/viz/test/test_gpu_service_holder.h"
#include "gpu/command_buffer/common/mailbox.h"
#include "gpu/command_buffer/service/command_buffer_task_executor.h"
#include "gpu/command_buffer/service/shared_context_state.h"
#include "gpu/command_buffer/service/shared_image/shared_image_factory.h"
#include "gpu/command_buffer/service/shared_image/shared_image_manager.h"
#include "gpu/command_buffer/service/shared_image/shared_image_representation.h"
#include "gpu/command_buffer/service/texture_manager.h"
#include "ui/gl/gl_bindings.h"

namespace gpu {

namespace {

bool MakeSharedContextCurrent(viz::TestGpuServiceHolder* holder) {
  scoped_refptr<SharedContextState> context_state =
      holder->GetSharedContextState();
  return context_state && context_state->MakeCurrent(/*surface=*/nullptr,
                                                     /*needs_gl=*/true);
}

}  // namespace

std::optional<bool> SharedContextUsesGLForSkia(
    viz::TestGpuServiceHolder* holder) {
  scoped_refptr<SharedContextState> context_state =
      holder->GetSharedContextState();
  if (!context_state) {
    return std::nullopt;
  }
  return context_state->GrContextIsGL();
}

std::vector<uint32_t> CreateGLTexturesInSharedContext(
    viz::TestGpuServiceHolder* holder,
    size_t count) {
  if (!MakeSharedContextCurrent(holder)) {
    return {};
  }
  std::vector<GLuint> textures(count);
  glGenTextures(textures.size(), textures.data());
  // A name only refers to a texture once it has been bound.
  for (GLuint texture : textures) {
    glBindTexture(GL_TEXTURE_2D, texture);
  }
  glBindTexture(GL_TEXTURE_2D, 0);
  return textures;
}

void DeleteGLTexturesInSharedContext(viz::TestGpuServiceHolder* holder,
                                     const std::vector<uint32_t>& textures) {
  if (!MakeSharedContextCurrent(holder)) {
    return;
  }
  glDeleteTextures(textures.size(), textures.data());
}

std::optional<SharedContextGLTextureInfo> GetGLTextureInSharedContext(
    viz::TestGpuServiceHolder* holder,
    const Mailbox& mailbox) {
  if (!MakeSharedContextCurrent(holder)) {
    return std::nullopt;
  }
  SharedImageRepresentationFactory representation_factory(
      holder->task_executor()->shared_image_manager(),
      /*memory_tracker=*/nullptr);
  std::unique_ptr<GLTexturePassthroughImageRepresentation> representation =
      representation_factory.ProduceGLTexturePassthrough(mailbox);
  if (!representation) {
    return std::nullopt;
  }
  SharedContextGLTextureInfo info;
  info.service_id = representation->GetTexturePassthrough()->service_id();
  info.exists = glIsTexture(info.service_id);
  return info;
}

}  // namespace gpu
