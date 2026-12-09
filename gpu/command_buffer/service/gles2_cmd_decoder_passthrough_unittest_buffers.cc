// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <algorithm>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/numerics/safe_conversions.h"
#include "gpu/command_buffer/service/gles2_cmd_decoder.h"
#include "gpu/command_buffer/service/gles2_cmd_decoder_passthrough.h"
#include "gpu/command_buffer/service/gles2_cmd_decoder_unittest.h"
#include "gpu/command_buffer/service/service_utils.h"
#include "ui/gl/gl_bindings.h"
#include "ui/gl/gl_context.h"
#include "ui/gl/gl_surface.h"
#include "ui/gl/init/gl_factory.h"

namespace gpu::gles2 {
namespace {

gl::glGenBuffersARBProc g_prev_gen_buffers_fn = nullptr;
gl::glDeleteBuffersARBProc g_prev_delete_buffers_fn = nullptr;
GLuint g_partial_gen_service_id = 0;
std::vector<GLuint>* g_deleted_buffer_service_ids = nullptr;

void GL_BINDING_CALL PartialFailGenBuffers(GLsizei n, GLuint* buffers) {
  if (n <= 0) {
    return;
  }
  // SAFETY: GL caller guarantees `buffers` points to `n` elements.
  auto out = UNSAFE_BUFFERS(base::span(buffers, base::checked_cast<size_t>(n)));
  g_prev_gen_buffers_fn(1, out.data());
  g_partial_gen_service_id = out[0];
  std::ranges::fill(out.subspan(1u), 0u);
}

void GL_BINDING_CALL RecordDeleteBuffers(GLsizei n, const GLuint* buffers) {
  if (n > 0 && g_deleted_buffer_service_ids) {
    // SAFETY: GL caller guarantees `buffers` points to `n` elements.
    auto ids =
        UNSAFE_BUFFERS(base::span(buffers, base::checked_cast<size_t>(n)));
    g_deleted_buffer_service_ids->insert(g_deleted_buffer_service_ids->end(),
                                         ids.begin(), ids.end());
  }
  g_prev_delete_buffers_fn(n, buffers);
}

void GL_BINDING_CALL ZeroGenBuffers(GLsizei n, GLuint* buffers) {
  if (n <= 0) {
    return;
  }
  // SAFETY: GL caller guarantees `buffers` points to `n` elements.
  std::ranges::fill(
      UNSAFE_BUFFERS(base::span(buffers, base::checked_cast<size_t>(n))), 0u);
}

GLuint GL_BINDING_CALL ZeroCreateProgram() {
  return 0;
}

GLsync GL_BINDING_CALL NullFenceSync(GLenum /*condition*/,
                                     GLbitfield /*flags*/) {
  return nullptr;
}

void GL_BINDING_CALL ZeroGenQueries(GLsizei n, GLuint* queries) {
  if (n <= 0) {
    return;
  }
  // SAFETY: GL caller guarantees `queries` points to `n` elements.
  std::ranges::fill(
      UNSAFE_BUFFERS(base::span(queries, base::checked_cast<size_t>(n))), 0u);
}

void GL_BINDING_CALL ZeroGenFramebuffers(GLsizei n, GLuint* framebuffers) {
  if (n <= 0) {
    return;
  }
  // SAFETY: GL caller guarantees `framebuffers` points to `n` elements.
  std::ranges::fill(
      UNSAFE_BUFFERS(base::span(framebuffers, base::checked_cast<size_t>(n))),
      0u);
}

}  // namespace

TEST_F(GLES3DecoderPassthroughTest, BindBufferBaseValidArgs) {
  GenHelper<cmds::GenBuffersImmediate>(kClientBufferId);
  cmds::BindBufferBase bind_cmd;
  bind_cmd.Init(GL_TRANSFORM_FEEDBACK_BUFFER, 2, kClientBufferId);
  EXPECT_EQ(error::kNoError, ExecuteCmd(bind_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
}

TEST_F(GLES3DecoderPassthroughTest, BindBufferRangeValidArgs) {
  const GLenum kTarget = GL_TRANSFORM_FEEDBACK_BUFFER;
  const GLintptr kRangeOffset = 4;
  const GLsizeiptr kRangeSize = 8;
  const GLsizeiptr kBufferSize = kRangeOffset + kRangeSize;

  GenHelper<cmds::GenBuffersImmediate>(kClientBufferId);
  cmds::BindBuffer bind_cmd;
  bind_cmd.Init(kTarget, kClientBufferId);
  EXPECT_EQ(error::kNoError, ExecuteCmd(bind_cmd));

  cmds::BufferData buffer_data_cmd;
  buffer_data_cmd.Init(kTarget, kBufferSize, 0, 0, GL_STREAM_DRAW);
  EXPECT_EQ(error::kNoError, ExecuteCmd(buffer_data_cmd));

  cmds::BindBufferRange bind_buffer_range_cmd;
  bind_buffer_range_cmd.Init(kTarget, 2, kClientBufferId, kRangeOffset,
                             kRangeSize);
  EXPECT_EQ(error::kNoError, ExecuteCmd(bind_buffer_range_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
}

TEST_F(GLES3DecoderPassthroughTest, BindBufferRangeValidArgsWithNoData) {
  const GLenum kTarget = GL_TRANSFORM_FEEDBACK_BUFFER;
  const GLintptr kRangeOffset = 4;
  const GLsizeiptr kRangeSize = 8;
  GenHelper<cmds::GenBuffersImmediate>(kClientBufferId);
  DoBindBuffer(kTarget, kClientBufferId);
  cmds::BindBufferRange cmd;
  cmd.Init(kTarget, 2, kClientBufferId, kRangeOffset, kRangeSize);
  EXPECT_EQ(error::kNoError, ExecuteCmd(cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
}

TEST_F(GLES3DecoderPassthroughTest, BindBufferRangeValidArgsWithLessData) {
  const GLenum kTarget = GL_TRANSFORM_FEEDBACK_BUFFER;
  const GLintptr kRangeOffset = 4;
  const GLsizeiptr kRangeSize = 8;
  const GLsizeiptr kBufferSize = kRangeOffset + kRangeSize - 4;
  GenHelper<cmds::GenBuffersImmediate>(kClientBufferId);
  DoBindBuffer(kTarget, kClientBufferId);
  DoBufferData(kTarget, kBufferSize, nullptr, GL_STREAM_DRAW);
  cmds::BindBufferRange cmd;
  cmd.Init(kTarget, 2, kClientBufferId, kRangeOffset, kRangeSize);
  EXPECT_EQ(error::kNoError, ExecuteCmd(cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
}

TEST_F(GLES3DecoderPassthroughTest, CopyBufferSubDataValidArgs) {
  const GLenum kTarget = GL_ELEMENT_ARRAY_BUFFER;
  const GLsizeiptr kSize = 64;
  const GLsizeiptr kHalfSize = kSize / 2;
  const GLintptr kReadOffset = 0;
  const GLintptr kWriteOffset = kHalfSize;
  const GLsizeiptr kCopySize = 5;
  const char kValue0 = 3;
  const char kValue1 = 21;

  // Set up the buffer so first half is kValue0 and second half is kValue1.
  GenHelper<cmds::GenBuffersImmediate>(kClientBufferId);
  DoBindBuffer(kTarget, kClientBufferId);
  DoBufferData(kTarget, kSize, nullptr, GL_STREAM_DRAW);
  base::HeapArray<char> data = base::HeapArray<char>::Uninit(kHalfSize);
  std::ranges::fill(data, kValue0);
  DoBufferSubData(kTarget, 0, kHalfSize, data.data());
  std::ranges::fill(data, kValue1);
  DoBufferSubData(kTarget, kHalfSize, kHalfSize, data.data());
  EXPECT_EQ(GL_NO_ERROR, GetGLError());

  cmds::CopyBufferSubData cmd;
  cmd.Init(kTarget, kTarget, kReadOffset, kWriteOffset, kCopySize);
  EXPECT_EQ(error::kNoError, ExecuteCmd(cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
}

TEST_F(GLES3DecoderPassthroughTest,
       GenBuffersZeroServiceIdDoesNotMapOrAllowPackUnpackOffset) {
  std::vector<GLuint> deleted_buffer_ids;
  g_prev_gen_buffers_fn = gl::g_current_gl_driver->fn.glGenBuffersARBFn;
  g_prev_delete_buffers_fn = gl::g_current_gl_driver->fn.glDeleteBuffersARBFn;
  g_partial_gen_service_id = 0;
  g_deleted_buffer_service_ids = &deleted_buffer_ids;
  gl::g_current_gl_driver->fn.glGenBuffersARBFn = &PartialFailGenBuffers;
  gl::g_current_gl_driver->fn.glDeleteBuffersARBFn = &RecordDeleteBuffers;
  base::ScopedClosureRunner restore_buffer_fns(base::BindOnce([]() {
    gl::g_current_gl_driver->fn.glGenBuffersARBFn = g_prev_gen_buffers_fn;
    gl::g_current_gl_driver->fn.glDeleteBuffersARBFn = g_prev_delete_buffers_fn;
    g_prev_gen_buffers_fn = nullptr;
    g_prev_delete_buffers_fn = nullptr;
    g_partial_gen_service_id = 0;
    g_deleted_buffer_service_ids = nullptr;
  }));

  GLuint client_ids[2] = {kNewClientId, kNewClientId + 1};
  auto& gen_cmd = *GetImmediateAs<cmds::GenBuffersImmediate>();
  gen_cmd.Init(2, client_ids);
  EXPECT_EQ(error::kNoError, ExecuteImmediateCmd(gen_cmd, sizeof(client_ids)));
  EXPECT_EQ(GL_OUT_OF_MEMORY, GetGLError());

  // Verify the partially allocated service ID was actually deleted and neither
  // client ID was inserted into buffer_id_map.
  ASSERT_NE(0u, g_partial_gen_service_id);
  EXPECT_TRUE(
      std::ranges::contains(deleted_buffer_ids, g_partial_gen_service_id));
  EXPECT_FALSE(
      GetPassthroughResources()->buffer_id_map.HasClientID(client_ids[0]));
  EXPECT_FALSE(
      GetPassthroughResources()->buffer_id_map.HasClientID(client_ids[1]));

  // Binding the ungenerated client ID to GL_PIXEL_PACK_BUFFER must fail with
  // GL_INVALID_OPERATION and reject raw PBO ReadPixels offsets.
  cmds::BindBuffer bind_pack_cmd;
  bind_pack_cmd.Init(GL_PIXEL_PACK_BUFFER, client_ids[1]);
  EXPECT_EQ(error::kNoError, ExecuteCmd(bind_pack_cmd));
  EXPECT_EQ(GL_INVALID_OPERATION, GetGLError());

  cmds::ReadPixels read_cmd;
  read_cmd.Init(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, /*pixels_shm_id=*/0,
                /*pixels_shm_offset=*/0x1000, /*result_shm_id=*/0,
                /*result_shm_offset=*/0, /*async=*/false);
  EXPECT_EQ(error::kInvalidArguments, ExecuteCmd(read_cmd));

  // Binding to GL_PIXEL_UNPACK_BUFFER must likewise fail and reject raw unpack
  // offsets.
  cmds::BindBuffer bind_unpack_cmd;
  bind_unpack_cmd.Init(GL_PIXEL_UNPACK_BUFFER, client_ids[1]);
  EXPECT_EQ(error::kNoError, ExecuteCmd(bind_unpack_cmd));
  EXPECT_EQ(GL_INVALID_OPERATION, GetGLError());

  cmds::TexImage2D tex_cmd;
  tex_cmd.Init(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE,
               /*pixels_shm_id=*/0, /*pixels_shm_offset=*/0x1000);
  EXPECT_EQ(error::kInvalidArguments, ExecuteCmd(tex_cmd));

  // Restore normal buffer generation. Also verify an earlier unchecked GL error
  // is preserved in the error state without failing subsequent GenBuffers.
  restore_buffer_fns.RunAndReset();
  cmds::CullFace invalid_cull_cmd;
  invalid_cull_cmd.Init(GL_TEXTURE_2D);
  EXPECT_EQ(error::kNoError, ExecuteCmd(invalid_cull_cmd));

  GenHelper<cmds::GenBuffersImmediate>(client_ids[1]);
  EXPECT_EQ(GL_INVALID_ENUM, GetGLError());
  EXPECT_TRUE(
      GetPassthroughResources()->buffer_id_map.HasClientID(client_ids[1]));

  EXPECT_EQ(error::kNoError, ExecuteCmd(bind_pack_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  DoBufferData(GL_PIXEL_PACK_BUFFER, 16, nullptr, GL_STATIC_DRAW);
  read_cmd.Init(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, /*pixels_shm_id=*/0,
                /*pixels_shm_offset=*/0, /*result_shm_id=*/0,
                /*result_shm_offset=*/0, /*async=*/false);
  EXPECT_EQ(error::kNoError, ExecuteCmd(read_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
}

TEST_F(GLES3DecoderPassthroughTest, GenBuffersOutOfMemoryLosesContext) {
  scoped_refptr<gl::GLContext> orig_context = gl::GLContext::GetCurrent();
  scoped_refptr<gl::GLSurface> orig_surface = gl::GLSurface::GetCurrent();
  ASSERT_TRUE(orig_context);
  ASSERT_TRUE(orig_surface);

  gl::GLDisplay* display = GetDecoder()->GetGLSurface()->GetGLDisplay();
  scoped_refptr<gl::GLSurface> webgl_surface =
      gl::init::CreateOffscreenGLSurface(display, gfx::Size(4, 4));
  ASSERT_TRUE(webgl_surface);
  scoped_refptr<gl::GLContext> oom_context = gl::init::CreateGLContext(
      orig_context->share_group(), webgl_surface.get(),
      GenerateGLContextAttribsForDecoder(
          CONTEXT_TYPE_OPENGLES3, gl::GpuPreference::kLowPower, group()));
  ASSERT_TRUE(oom_context);
  ASSERT_TRUE(oom_context->MakeCurrent(webgl_surface.get()));
  base::ScopedClosureRunner restore_orig_context(base::BindOnce(
      [](scoped_refptr<gl::GLContext> ctx, scoped_refptr<gl::GLSurface> surf) {
        EXPECT_TRUE(ctx->MakeCurrent(surf.get()));
      },
      orig_context, orig_surface));

  FakeCommandBufferServiceBase webgl_service;
  auto webgl_decoder = std::make_unique<GLES2DecoderPassthroughImpl>(
      this, &webgl_service, GetDecoder()->outputter(), group());
  ASSERT_EQ(webgl_decoder->Initialize(webgl_surface, oom_context,
                                      webgl_surface->IsSurfaceless(),
                                      CONTEXT_TYPE_OPENGLES3,
                                      /*lose_context_when_out_of_memory=*/true),
            gpu::ContextResult::kSuccess);
  webgl_decoder->BeginDecoding();

  gl::glGenBuffersARBProc prev_gen_buffers_fn =
      gl::g_current_gl_driver->fn.glGenBuffersARBFn;
  gl::g_current_gl_driver->fn.glGenBuffersARBFn = &ZeroGenBuffers;
  base::ScopedClosureRunner restore_gen_buffers(base::BindOnce(
      [](gl::glGenBuffersARBProc prev) {
        gl::g_current_gl_driver->fn.glGenBuffersARBFn = prev;
      },
      prev_gen_buffers_fn));

  GLuint client_id = kNewClientId;
  alignas(cmds::GenBuffersImmediate)
      int8_t cmd_buffer[sizeof(cmds::GenBuffersImmediate) + sizeof(client_id)];
  auto& gen_cmd = *reinterpret_cast<cmds::GenBuffersImmediate*>(&cmd_buffer);
  gen_cmd.Init(1, &client_id);
  int entries_processed = 0;
  EXPECT_EQ(error::kLostContext,
            webgl_decoder->DoCommands(1, &cmd_buffer,
                                      ComputeNumEntries(sizeof(cmd_buffer)),
                                      &entries_processed));
  EXPECT_TRUE(webgl_decoder->WasContextLost());
  EXPECT_TRUE(GetDecoder()->WasContextLost());
  EXPECT_FALSE(GetPassthroughResources()->buffer_id_map.HasClientID(client_id));

  restore_gen_buffers.RunAndReset();
  webgl_decoder->EndDecoding();
  webgl_decoder->Destroy(!webgl_decoder->WasContextLost());
  webgl_decoder.reset();
  oom_context = nullptr;
  webgl_surface = nullptr;
  restore_orig_context.RunAndReset();
}

TEST_F(GLES3DecoderPassthroughTest,
       StalePixelPackAndUnpackBindingRejectedAtSink) {
  GenHelper<cmds::GenBuffersImmediate>(kClientBufferId);
  DoBindBuffer(GL_PIXEL_PACK_BUFFER, kClientBufferId);
  DoBufferData(GL_PIXEL_PACK_BUFFER, 16, nullptr, GL_STATIC_DRAW);
  DoBindBuffer(GL_PIXEL_UNPACK_BUFFER, kClientBufferId);
  EXPECT_EQ(GL_NO_ERROR, GetGLError());

  // Simulate ANGLE losing the actual PBO bindings behind the decoder's back
  // while bound_buffers_ still records kClientBufferId.
  gl::g_current_gl_context->glBindBufferFn(GL_PIXEL_PACK_BUFFER, 0);
  gl::g_current_gl_context->glBindBufferFn(GL_PIXEL_UNPACK_BUFFER, 0);

  cmds::ReadPixels read_cmd;
  read_cmd.Init(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, /*pixels_shm_id=*/0,
                /*pixels_shm_offset=*/0x1000, /*result_shm_id=*/0,
                /*result_shm_offset=*/0, /*async=*/false);
  EXPECT_EQ(error::kInvalidArguments, ExecuteCmd(read_cmd));

  cmds::TexImage2D tex_cmd;
  tex_cmd.Init(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE,
               /*pixels_shm_id=*/0, /*pixels_shm_offset=*/0x1000);
  EXPECT_EQ(error::kInvalidArguments, ExecuteCmd(tex_cmd));
}

TEST_F(GLES3DecoderPassthroughTest,
       PixelPackAndUnpackBufferDeletedInSharedContextStillAllowed) {
  GenHelper<cmds::GenBuffersImmediate>(kClientBufferId);
  DoBindBuffer(GL_PIXEL_PACK_BUFFER, kClientBufferId);
  DoBufferData(GL_PIXEL_PACK_BUFFER, 16, nullptr, GL_STATIC_DRAW);
  DoBindBuffer(GL_PIXEL_UNPACK_BUFFER, kClientBufferId);

  GenHelper<cmds::GenTexturesImmediate>(kClientTextureId);
  DoBindTexture(GL_TEXTURE_2D, kClientTextureId);
  EXPECT_EQ(GL_NO_ERROR, GetGLError());

  GLuint service_id = 0;
  ASSERT_TRUE(GetPassthroughResources()->buffer_id_map.GetServiceID(
      kClientBufferId, &service_id));
  ASSERT_NE(0u, service_id);

  // Simulate another context in the same share group deleting the buffer:
  // buffer_id_map drops the client ID while ANGLE keeps the service object
  // bound in this context until unbound.
  GetPassthroughResources()->buffer_id_map.RemoveClientID(kClientBufferId);
  base::ScopedClosureRunner cleanup_service_buffer(base::BindOnce(
      [](GLuint id) {
        gl::g_current_gl_context->glBindBufferFn(GL_PIXEL_PACK_BUFFER, 0);
        gl::g_current_gl_context->glBindBufferFn(GL_PIXEL_UNPACK_BUFFER, 0);
        gl::g_current_gl_context->glDeleteBuffersARBFn(1, &id);
      },
      service_id));

  cmds::ReadPixels read_cmd;
  read_cmd.Init(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, /*pixels_shm_id=*/0,
                /*pixels_shm_offset=*/0, /*result_shm_id=*/0,
                /*result_shm_offset=*/0, /*async=*/false);
  EXPECT_EQ(error::kNoError, ExecuteCmd(read_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());

  cmds::TexImage2D tex_cmd;
  tex_cmd.Init(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE,
               /*pixels_shm_id=*/0, /*pixels_shm_offset=*/0);
  EXPECT_EQ(error::kNoError, ExecuteCmd(tex_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
}

TEST_F(GLES3DecoderPassthroughTest,
       CreateProgramShaderAndFenceSyncFailureDoesNotMapZeroServiceId) {
  // Invalid shader enum should record GL_INVALID_ENUM without losing context
  // and without mapping the client ID to service ID 0.
  cmds::CreateShader invalid_shader_cmd;
  invalid_shader_cmd.Init(GL_TEXTURE_2D, kNewClientId);
  EXPECT_EQ(error::kNoError, ExecuteCmd(invalid_shader_cmd));
  EXPECT_EQ(GL_INVALID_ENUM, GetGLError());
  EXPECT_FALSE(GetDecoder()->WasContextLost());
  EXPECT_FALSE(
      GetPassthroughResources()->shader_id_map.HasClientID(kNewClientId));

  // Valid shader creation should succeed and map to a non-zero service ID.
  cmds::CreateShader valid_shader_cmd;
  valid_shader_cmd.Init(GL_VERTEX_SHADER, kNewClientId);
  EXPECT_EQ(error::kNoError, ExecuteCmd(valid_shader_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  GLuint shader_service_id = 0;
  EXPECT_TRUE(GetPassthroughResources()->shader_id_map.GetServiceID(
      kNewClientId, &shader_service_id));
  EXPECT_NE(0u, shader_service_id);

  // Failed program creation returning 0 should record GL_OUT_OF_MEMORY and not
  // map the client ID to service ID 0.
  gl::glCreateProgramProc prev_create_program_fn =
      gl::g_current_gl_driver->fn.glCreateProgramFn;
  gl::g_current_gl_driver->fn.glCreateProgramFn = &ZeroCreateProgram;
  base::ScopedClosureRunner restore_create_program(base::BindOnce(
      [](gl::glCreateProgramProc prev) {
        gl::g_current_gl_driver->fn.glCreateProgramFn = prev;
      },
      prev_create_program_fn));

  cmds::CreateProgram failed_program_cmd;
  failed_program_cmd.Init(kNewClientId + 1);
  EXPECT_EQ(error::kNoError, ExecuteCmd(failed_program_cmd));
  EXPECT_EQ(GL_OUT_OF_MEMORY, GetGLError());
  EXPECT_FALSE(
      GetPassthroughResources()->program_id_map.HasClientID(kNewClientId + 1));

  restore_create_program.RunAndReset();
  EXPECT_EQ(error::kNoError, ExecuteCmd(failed_program_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  GLuint program_service_id = 0;
  EXPECT_TRUE(GetPassthroughResources()->program_id_map.GetServiceID(
      kNewClientId + 1, &program_service_id));
  EXPECT_NE(0u, program_service_id);

  // Nullptr FenceSync return records GL_OUT_OF_MEMORY without mapping 0.
  gl::glFenceSyncProc prev_fence_sync_fn =
      gl::g_current_gl_driver->fn.glFenceSyncFn;
  gl::g_current_gl_driver->fn.glFenceSyncFn = &NullFenceSync;
  base::ScopedClosureRunner restore_fence_sync(base::BindOnce(
      [](gl::glFenceSyncProc prev) {
        gl::g_current_gl_driver->fn.glFenceSyncFn = prev;
      },
      prev_fence_sync_fn));

  cmds::FenceSync sync_cmd;
  sync_cmd.Init(kNewClientId + 2);
  EXPECT_EQ(error::kNoError, ExecuteCmd(sync_cmd));
  EXPECT_EQ(GL_OUT_OF_MEMORY, GetGLError());
  EXPECT_FALSE(
      GetPassthroughResources()->sync_id_map.HasClientID(kNewClientId + 2));

  restore_fence_sync.RunAndReset();
  EXPECT_EQ(error::kNoError, ExecuteCmd(sync_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  uintptr_t sync_service_id = 0;
  EXPECT_TRUE(GetPassthroughResources()->sync_id_map.GetServiceID(
      kNewClientId + 2, &sync_service_id));
  EXPECT_NE(0u, sync_service_id);
}

TEST_F(GLES2DecoderPassthroughTest, GenQueriesEmulatedSucceeds) {
  ASSERT_FALSE(GetDecoder()->features().occlusion_query_boolean);
  GLuint emulated_query_id = kNewClientId;
  auto& gen_cmd = *GetImmediateAs<cmds::GenQueriesEXTImmediate>();
  gen_cmd.Init(1, &emulated_query_id);
  EXPECT_EQ(error::kNoError,
            ExecuteImmediateCmd(gen_cmd, sizeof(emulated_query_id)));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());

  auto* sync = GetSharedMemoryAs<QuerySync*>();
  sync->Reset();
  cmds::BeginQueryEXT begin_cmd;
  begin_cmd.Init(GL_COMMANDS_ISSUED_CHROMIUM, emulated_query_id,
                 shared_memory_id_, kSharedMemoryOffset);
  EXPECT_EQ(error::kNoError, ExecuteCmd(begin_cmd));

  cmds::EndQueryEXT end_cmd;
  end_cmd.Init(GL_COMMANDS_ISSUED_CHROMIUM, 1);
  EXPECT_EQ(error::kNoError, ExecuteCmd(end_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
}

TEST_F(GLES3DecoderPassthroughTest,
       GenQueriesHardwareFailureDoesNotMapZeroServiceId) {
  ASSERT_TRUE(GetDecoder()->features().occlusion_query_boolean);
  gl::glGenQueriesProc prev_gen_queries_fn =
      gl::g_current_gl_driver->fn.glGenQueriesFn;
  gl::g_current_gl_driver->fn.glGenQueriesFn = &ZeroGenQueries;
  base::ScopedClosureRunner restore_gen_queries(base::BindOnce(
      [](gl::glGenQueriesProc prev) {
        gl::g_current_gl_driver->fn.glGenQueriesFn = prev;
      },
      prev_gen_queries_fn));

  GLuint query_client_id = kNewClientId;
  auto& gen_cmd = *GetImmediateAs<cmds::GenQueriesEXTImmediate>();
  gen_cmd.Init(1, &query_client_id);
  EXPECT_EQ(error::kNoError,
            ExecuteImmediateCmd(gen_cmd, sizeof(query_client_id)));
  EXPECT_EQ(GL_OUT_OF_MEMORY, GetGLError());

  // Because query_client_id was not inserted into query_id_map_, re-generating
  // the same client ID succeeds once glGenQueries works again.
  restore_gen_queries.RunAndReset();
  gen_cmd.Init(1, &query_client_id);
  EXPECT_EQ(error::kNoError,
            ExecuteImmediateCmd(gen_cmd, sizeof(query_client_id)));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
}

TEST_F(GLES3DecoderPassthroughTest,
       SetReadbackBufferShadowAllocationRejectsZeroBufferId) {
  cmds::SetReadbackBufferShadowAllocationINTERNAL cmd;
  cmd.Init(/*buffer_id=*/0, shared_memory_id_, kSharedMemoryOffset,
           /*size=*/16);
  EXPECT_EQ(error::kNoError, ExecuteCmd(cmd));
  EXPECT_EQ(GL_INVALID_OPERATION, GetGLError());
}

TEST_F(GLES3DecoderPassthroughTest,
       EmulatedDefaultFramebufferZeroFboFailsInitializeCleanly) {
  gl::glGenFramebuffersEXTProc prev_gen_fbos_fn =
      gl::g_current_gl_driver->fn.glGenFramebuffersEXTFn;
  gl::g_current_gl_driver->fn.glGenFramebuffersEXTFn = &ZeroGenFramebuffers;
  base::ScopedClosureRunner restore_gen_fbos(base::BindOnce(
      [](gl::glGenFramebuffersEXTProc prev) {
        gl::g_current_gl_driver->fn.glGenFramebuffersEXTFn = prev;
      },
      prev_gen_fbos_fn));

  GLES2DecoderPassthroughImpl::EmulatedDefaultFramebuffer fbo(GetDecoder());
  EXPECT_FALSE(fbo.Initialize(gfx::Size(64, 64)));
  EXPECT_EQ(0u, fbo.framebuffer_service_id);
  EXPECT_EQ(nullptr, fbo.texture);

  // Destroy(/*have_context=*/false) must tolerate a null texture after an
  // early Initialize() failure.
  restore_gen_fbos.RunAndReset();
  fbo.Destroy(/*have_context=*/false);
  fbo.Destroy(/*have_context=*/true);
}

}  // namespace gpu::gles2
