// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <GLES2/gl2chromium.h>
#include <GLES2/gl2ext.h>
#include <GLES2/gl2extchromium.h>
#include <GLES3/gl3.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <string_view>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "build/build_config.h"
#include "gpu/command_buffer/client/gles2_implementation.h"
#include "gpu/command_buffer/service/context_group.h"
#include "gpu/command_buffer/tests/gl_manager.h"
#include "gpu/command_buffer/tests/gl_test_utils.h"
#include "gpu/config/gpu_driver_bug_workarounds.h"
#include "gpu/config/gpu_test_config.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#define SHADER(Src) #Src

namespace gpu {

class GetBufferSubDataTest : public testing::Test {
 protected:
  static const GLsizei kCanvasSize = 4;

  void SetUp() override {
    GLManager::Options options;
    options.size = gfx::Size(kCanvasSize, kCanvasSize);
    options.context_type = CONTEXT_TYPE_OPENGLES3;

    gl_.Initialize(options);
    if (gl_.gles2_implementation()) {
      gl_.gles2_implementation()->SetErrorMessageCallback(base::BindRepeating(
          &GetBufferSubDataTest::OnErrorMessage, base::Unretained(this)));
    }
  }

  // Counts the performance warning glGetBufferSubDataCHROMIUM sends when a
  // tracked READ buffer misses the shadow copy and takes the blocking path.
  void OnErrorMessage(const char* message, int32_t id) {
    if (std::string_view(message).find(
            "read back without waiting on a fence") != std::string_view::npos) {
      ++shadow_miss_count_;
    }
  }

  bool ShouldSkipTest() const {
    // If a driver isn't capable of supporting ES3 context, creating
    // ContextGroup will fail.
    // See crbug.com/654709.
    return (!gl_.decoder() || !gl_.decoder()->GetContextGroup());
  }

  void TearDown() override { gl_.Destroy(); }

  GLuint SetupSimpleProgram(GLint* ret_position_loc) {
    static const char* v_shader_src =
        SHADER(attribute vec2 a_position;
               void main() { gl_Position = vec4(a_position, 0.0, 1.0); });
    static const char* f_shader_src =
        SHADER(precision mediump float;
               void main() { gl_FragColor = vec4(1.0, 0.0, 0.0, 1.0); });
    GLuint program = GLTestHelper::LoadProgram(v_shader_src, f_shader_src);
    EXPECT_LT(0u, program);
    glUseProgram(program);
    *ret_position_loc = glGetAttribLocation(program, "a_position");
    EXPECT_LE(0, *ret_position_loc);
    return program;
  }

  GLuint SetupTransformFeedbackProgram(GLint* ret_position_loc) {
    static const char* v_shader_src =
        "#version 300 es\n"
        "in vec2 a_position;\n"
        "out vec3 var0;\n"
        "out vec2 var1;\n"
        "void main() {\n"
        "  var0 = vec3(a_position, 0.5);\n"
        "  var1 = a_position;\n"
        "  gl_Position = vec4(a_position, 0.0, 1.0);\n"
        "}";
    static const char* f_shader_src =
        "#version 300 es\n"
        "precision mediump float;\n"
        "out vec4 color;\n"
        "in vec3 var0;\n"
        "in vec2 var1;\n"
        "void main() {\n"
        "  color = vec4(0.0, 1.0, 0.0, 1.0);\n"
        "}";
    static const char* varyings[] = {"var0", "var1"};
    GLuint program = GLTestHelper::LoadProgram(v_shader_src, f_shader_src);
    EXPECT_LT(0u, program);
    glTransformFeedbackVaryings(program, 2, varyings, GL_SEPARATE_ATTRIBS);
    glLinkProgram(program);
    GLint link_status = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &link_status);
    EXPECT_EQ(GL_TRUE, link_status);
    glUseProgram(program);
    *ret_position_loc = glGetAttribLocation(program, "a_position");
    EXPECT_LE(0, *ret_position_loc);
    return program;
  }

  // Signals the service to fill the shadow copies of all *_READ buffers written
  // so far, and waits until that has happened. After this, the next
  // glGetBufferSubDataCHROMIUM of such a buffer is served from the shadow copy
  // unless the buffer has been written (and the shadow invalidated) since.
  // Returns false if the query did not complete.
  [[nodiscard]] bool UpdateReadbackShadowCopies() {
    GLuint query = 0;
    glGenQueriesEXT(1, &query);
    glBeginQueryEXT(GL_READBACK_SHADOW_COPIES_UPDATED_CHROMIUM, query);
    glEndQueryEXT(GL_READBACK_SHADOW_COPIES_UPDATED_CHROMIUM);
    glFinish();
    GLuint available = 0;
    glGetQueryObjectuivEXT(query, GL_QUERY_RESULT_AVAILABLE_EXT, &available);
    glDeleteQueriesEXT(1, &query);
    GLTestHelper::CheckGLError("no errors", __LINE__);
    return available;
  }

  template <size_t N>
  void ExpectBufferContents(GLenum target,
                            const std::array<uint8_t, N>& expected) {
    std::array<uint8_t, N> out = {};
    glGetBufferSubDataCHROMIUM(target, 0, N, out.data());
    GLTestHelper::CheckGLError("no errors", __LINE__);
    EXPECT_EQ(expected, out);
  }

  // Like ExpectBufferContents(), but also expects the read to be served from
  // the shadow copy rather than the blocking path.
  template <size_t N>
  void ExpectShadowCopyContents(GLenum target,
                                const std::array<uint8_t, N>& expected) {
    int misses_before = shadow_miss_count_;
    ExpectBufferContents(target, expected);
    EXPECT_EQ(misses_before, shadow_miss_count_)
        << "read did not use the shadow copy";
  }

  // Creates a GL_STATIC_READ buffer holding `data`, bound to `target`.
  template <size_t N>
  GLuint CreateReadBuffer(GLenum target, const std::array<uint8_t, N>& data) {
    GLuint buffer = 0;
    glGenBuffers(1, &buffer);
    glBindBuffer(target, buffer);
    glBufferData(target, N, data.data(), GL_STATIC_READ);
    return buffer;
  }

  template <size_t N>
  static std::array<uint8_t, N> MakeData(uint8_t seed) {
    std::array<uint8_t, N> data;
    for (size_t i = 0; i < N; ++i) {
      data[i] = static_cast<uint8_t>(seed + i * 3);
    }
    return data;
  }

  GLManager gl_;
  int shadow_miss_count_ = 0;
};

TEST_F(GetBufferSubDataTest, TransformFeedback) {
  if (ShouldSkipTest()) {
    return;
  }

  GLuint transform_feedback = 0;
  glGenTransformFeedbacks(1, &transform_feedback);
  glBindTransformFeedback(GL_TRANSFORM_FEEDBACK, transform_feedback);
  GLTestHelper::CheckGLError("no errors", __LINE__);

  GLuint transform_feedback_buffer[2];
  glGenBuffers(2, transform_feedback_buffer);
  EXPECT_LT(0u, transform_feedback_buffer[0]);
  EXPECT_LT(0u, transform_feedback_buffer[1]);
  glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0,
                   transform_feedback_buffer[0]);
  glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, 3 * 6 * sizeof(float), nullptr,
               GL_STATIC_READ);
  glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 1,
                   transform_feedback_buffer[1]);
  glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, 2 * 6 * sizeof(float), nullptr,
               GL_STATIC_READ);
  GLTestHelper::CheckGLError("no errors", __LINE__);

  GLint position_loc = 0;
  SetupTransformFeedbackProgram(&position_loc);
  GLTestHelper::CheckGLError("no errors", __LINE__);

  GLuint buffer = GLTestHelper::SetupUnitQuad(position_loc);
  GLTestHelper::CheckGLError("no errors", __LINE__);
  EXPECT_LT(0u, buffer);

  uint8_t buffer_data[6] = {0};
  glGetBufferSubDataCHROMIUM(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 6, buffer_data);
  GLTestHelper::CheckGLError("no errors", __LINE__);

  glBeginTransformFeedback(GL_TRIANGLES);
  GLTestHelper::CheckGLError("no errors", __LINE__);

  glGetBufferSubDataCHROMIUM(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 6, buffer_data);
  EXPECT_EQ(static_cast<GLenum>(GL_INVALID_OPERATION), glGetError());

  // Bind the used buffer to another binding target and try to map it using
  // that target - should still fail.
  glBindBuffer(GL_PIXEL_PACK_BUFFER, transform_feedback_buffer[0]);
  GLTestHelper::CheckGLError("no errors", __LINE__);

  glGetBufferSubDataCHROMIUM(GL_PIXEL_PACK_BUFFER, 0, 6, buffer_data);
  EXPECT_EQ(static_cast<GLenum>(GL_INVALID_OPERATION), glGetError());

  glEndTransformFeedback();
  GLTestHelper::CheckGLError("no errors", __LINE__);

  glGetBufferSubDataCHROMIUM(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 6, buffer_data);
  GLTestHelper::CheckGLError("no errors", __LINE__);
}

// Tests end-to-end that GetBufferSubData delivers exact buffer contents
// with the workaround forced on, on both decoders (crbug.com/558109451).
TEST_F(GetBufferSubDataTest, GetBufferSubDataHealthyWithResetCheckWorkaround) {
  GLManager::Options options;
  options.size = gfx::Size(kCanvasSize, kCanvasSize);
  options.context_type = CONTEXT_TYPE_OPENGLES3;
  GpuDriverBugWorkarounds workarounds;
  workarounds.check_graphics_reset_status_after_readback = true;
  gl_.Destroy();
  gl_.InitializeWithWorkarounds(options, workarounds);
  if (ShouldSkipTest()) {
    return;
  }

  constexpr GLsizeiptr kSize = 64;
  std::array<uint8_t, kSize> data;
  for (GLsizeiptr i = 0; i < kSize; ++i) {
    data[i] = static_cast<uint8_t>(i * 3 + 1);
  }

  GLuint buffer = 0;
  glGenBuffers(1, &buffer);
  EXPECT_LT(0u, buffer);
  glBindBuffer(GL_PIXEL_PACK_BUFFER, buffer);
  glBufferData(GL_PIXEL_PACK_BUFFER, kSize, data.data(), GL_STATIC_DRAW);
  GLTestHelper::CheckGLError("no errors", __LINE__);

  std::array<uint8_t, kSize> out = {};
  glGetBufferSubDataCHROMIUM(GL_PIXEL_PACK_BUFFER, 0, kSize, out.data());
  GLTestHelper::CheckGLError("no errors", __LINE__);

  for (GLsizeiptr i = 0; i < kSize; ++i) {
    EXPECT_EQ(data[i], out[i]) << "byte " << i;
  }
  ASSERT_TRUE(gl_.decoder());
  EXPECT_FALSE(gl_.decoder()->WasContextLost());
}

// The readback shadow copy must reflect the data uploaded with glBufferData.
TEST_F(GetBufferSubDataTest, ShadowCopyAfterBufferData) {
  if (ShouldSkipTest()) {
    return;
  }
  constexpr size_t kSize = 64;
  auto data = MakeData<kSize>(1);

  CreateReadBuffer(GL_COPY_WRITE_BUFFER, data);
  ASSERT_TRUE(UpdateReadbackShadowCopies());

  // Re-specifying the data after the shadow copy was taken must be visible.
  auto data2 = MakeData<kSize>(100);
  glBufferData(GL_COPY_WRITE_BUFFER, kSize, data2.data(), GL_STATIC_READ);
  ExpectBufferContents(GL_COPY_WRITE_BUFFER, data2);
  ASSERT_TRUE(UpdateReadbackShadowCopies());
  ExpectShadowCopyContents(GL_COPY_WRITE_BUFFER, data2);
}

// Re-specifying a READ buffer with a non-READ usage must not leave a stale
// shadow copy behind.
TEST_F(GetBufferSubDataTest, ShadowCopyAfterBufferDataWithNonReadUsage) {
  if (ShouldSkipTest()) {
    return;
  }
  constexpr size_t kSize = 64;
  auto data = MakeData<kSize>(1);
  auto data2 = MakeData<kSize>(100);

  CreateReadBuffer(GL_COPY_WRITE_BUFFER, data);
  ASSERT_TRUE(UpdateReadbackShadowCopies());

  glBufferData(GL_COPY_WRITE_BUFFER, kSize, data2.data(), GL_STATIC_DRAW);
  ExpectBufferContents(GL_COPY_WRITE_BUFFER, data2);
  ASSERT_TRUE(UpdateReadbackShadowCopies());
  ExpectBufferContents(GL_COPY_WRITE_BUFFER, data2);
}

TEST_F(GetBufferSubDataTest, ShadowCopyAfterBufferSubData) {
  if (ShouldSkipTest()) {
    return;
  }
  constexpr size_t kSize = 64;
  auto data = MakeData<kSize>(1);

  CreateReadBuffer(GL_COPY_WRITE_BUFFER, data);
  ASSERT_TRUE(UpdateReadbackShadowCopies());

  auto patch = MakeData<16>(200);
  glBufferSubData(GL_COPY_WRITE_BUFFER, 8, patch.size(), patch.data());
  std::copy(patch.begin(), patch.end(), data.begin() + 8);
  ExpectBufferContents(GL_COPY_WRITE_BUFFER, data);
  ASSERT_TRUE(UpdateReadbackShadowCopies());
  ExpectShadowCopyContents(GL_COPY_WRITE_BUFFER, data);
}

TEST_F(GetBufferSubDataTest, ShadowCopyAfterMapBufferSubData) {
  if (ShouldSkipTest()) {
    return;
  }
  constexpr size_t kSize = 64;
  auto data = MakeData<kSize>(1);

  CreateReadBuffer(GL_COPY_WRITE_BUFFER, data);
  ASSERT_TRUE(UpdateReadbackShadowCopies());

  auto patch = MakeData<16>(200);
  void* mem = glMapBufferSubDataCHROMIUM(GL_COPY_WRITE_BUFFER, 4, patch.size(),
                                         GL_WRITE_ONLY);
  ASSERT_TRUE(mem);
  // SAFETY: glMapBufferSubDataCHROMIUM returns `patch.size()` writable bytes.
  UNSAFE_BUFFERS(base::span(static_cast<uint8_t*>(mem), patch.size()))
      .copy_from(patch);
  glUnmapBufferSubDataCHROMIUM(mem);
  std::copy(patch.begin(), patch.end(), data.begin() + 4);
  ExpectBufferContents(GL_COPY_WRITE_BUFFER, data);
  ASSERT_TRUE(UpdateReadbackShadowCopies());
  ExpectShadowCopyContents(GL_COPY_WRITE_BUFFER, data);
}

// GPU writes via CopyBufferSubData into the destination invalidate its shadow.
#if BUILDFLAG(IS_ANDROID)
// TODO(crbug.com/571218893): glCopyBufferSubData's result is not visible to
// the following readback on Android emulators (observed on android-x64-rel and
// the 12L automotive emulator).
#define MAYBE_ShadowCopyAfterCopyBufferSubData \
  DISABLED_ShadowCopyAfterCopyBufferSubData
#else
#define MAYBE_ShadowCopyAfterCopyBufferSubData ShadowCopyAfterCopyBufferSubData
#endif
TEST_F(GetBufferSubDataTest, MAYBE_ShadowCopyAfterCopyBufferSubData) {
  if (ShouldSkipTest()) {
    return;
  }
  constexpr size_t kSize = 64;
  auto data = MakeData<kSize>(1);
  auto src_data = MakeData<16>(200);

  GLuint src = 0;
  glGenBuffers(1, &src);
  glBindBuffer(GL_COPY_READ_BUFFER, src);
  glBufferData(GL_COPY_READ_BUFFER, src_data.size(), src_data.data(),
               GL_STATIC_DRAW);
  CreateReadBuffer(GL_COPY_WRITE_BUFFER, data);
  ASSERT_TRUE(UpdateReadbackShadowCopies());

  glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0, 12,
                      src_data.size());
  GLTestHelper::CheckGLError("no errors", __LINE__);
  std::copy(src_data.begin(), src_data.end(), data.begin() + 12);
  ExpectBufferContents(GL_COPY_WRITE_BUFFER, data);
  ASSERT_TRUE(UpdateReadbackShadowCopies());
  ExpectShadowCopyContents(GL_COPY_WRITE_BUFFER, data);
}

// GPU writes via ReadPixels into a pixel pack buffer invalidate the shadow.
TEST_F(GetBufferSubDataTest, ShadowCopyAfterReadPixelsToPixelPackBuffer) {
  if (ShouldSkipTest()) {
    return;
  }
  constexpr size_t kSize = kCanvasSize * kCanvasSize * 4;
  std::array<uint8_t, kSize> zeros = {};

  CreateReadBuffer(GL_PIXEL_PACK_BUFFER, zeros);
  ASSERT_TRUE(UpdateReadbackShadowCopies());

  glClearColor(1.0f, 0.0f, 1.0f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  glReadPixels(0, 0, kCanvasSize, kCanvasSize, GL_RGBA, GL_UNSIGNED_BYTE,
               nullptr);
  GLTestHelper::CheckGLError("no errors", __LINE__);

  std::array<uint8_t, kSize> expected;
  for (size_t i = 0; i < kSize; i += 4) {
    expected[i] = 255;
    expected[i + 1] = 0;
    expected[i + 2] = 255;
    expected[i + 3] = 255;
  }
  ExpectBufferContents(GL_PIXEL_PACK_BUFFER, expected);
  ASSERT_TRUE(UpdateReadbackShadowCopies());
  ExpectShadowCopyContents(GL_PIXEL_PACK_BUFFER, expected);
}

// Transform feedback writes aren't tracked automatically; the application
// must call glInvalidateReadbackBufferShadowDataCHROMIUM.
TEST_F(GetBufferSubDataTest, ShadowCopyAfterTransformFeedback) {
  if (ShouldSkipTest()) {
    return;
  }

  GLuint transform_feedback = 0;
  glGenTransformFeedbacks(1, &transform_feedback);
  glBindTransformFeedback(GL_TRANSFORM_FEEDBACK, transform_feedback);

  constexpr GLsizeiptr kVar0Size = 3 * 6 * sizeof(float);
  constexpr GLsizeiptr kVar1Size = 2 * 6 * sizeof(float);
  GLuint tf_buffers[2] = {};
  glGenBuffers(2, tf_buffers);
  std::array<uint8_t, kVar0Size> zeros0 = {};
  std::array<uint8_t, kVar1Size> zeros1 = {};
  glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, tf_buffers[0]);
  glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, kVar0Size, zeros0.data(),
               GL_STATIC_READ);
  glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 1, tf_buffers[1]);
  glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, kVar1Size, zeros1.data(),
               GL_STATIC_READ);
  GLTestHelper::CheckGLError("no errors", __LINE__);

  GLint position_loc = 0;
  SetupTransformFeedbackProgram(&position_loc);
  GLuint quad = GLTestHelper::SetupUnitQuad(position_loc);
  EXPECT_LT(0u, quad);
  GLTestHelper::CheckGLError("no errors", __LINE__);

  // Shadow copies now hold zeros.
  ASSERT_TRUE(UpdateReadbackShadowCopies());

  glBeginTransformFeedback(GL_TRIANGLES);
  glDrawArrays(GL_TRIANGLES, 0, 6);
  glEndTransformFeedback();
  gl_.gles2_implementation()->InvalidateReadbackBufferShadowDataCHROMIUM(
      tf_buffers[0]);
  gl_.gles2_implementation()->InvalidateReadbackBufferShadowDataCHROMIUM(
      tf_buffers[1]);
  GLTestHelper::CheckGLError("no errors", __LINE__);

  // var0 = vec3(a_position, 0.5): the z component of each vertex is 0.5.
  // Read through the generic transform feedback binding: binding the buffer to
  // a non-TF target while it is attached to the bound transform feedback object
  // is an INVALID_OPERATION on the validating decoder.
  glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, tf_buffers[0]);
  auto expect_var0 = [&]() {
    std::array<float, 18> var0 = {};
    glGetBufferSubDataCHROMIUM(GL_TRANSFORM_FEEDBACK_BUFFER, 0, sizeof(var0),
                               var0.data());
    GLTestHelper::CheckGLError("no errors", __LINE__);
    for (int v = 0; v < 6; ++v) {
      EXPECT_EQ(0.5f, var0[v * 3 + 2]) << "vertex " << v;
    }
  };

  // Before a fence, the read takes the blocking path.
  expect_var0();

  // After a fence, the read is served from the refreshed shadow copy.
  ASSERT_TRUE(UpdateReadbackShadowCopies());
  int misses_before = shadow_miss_count_;
  expect_var0();
  EXPECT_EQ(misses_before, shadow_miss_count_)
      << "read did not use the shadow copy";
}

// Deleting a tracked buffer must drop its shadow copy. A new buffer that reuses
// the id must not be served the old contents, so it isn't given storage here:
// glBufferData would untrack the id by itself and hide a missing cleanup.
TEST_F(GetBufferSubDataTest, ShadowCopyAfterDeleteBuffer) {
  if (ShouldSkipTest()) {
    return;
  }
  constexpr size_t kSize = 64;
  auto data = MakeData<kSize>(1);

  GLuint buffer = CreateReadBuffer(GL_COPY_WRITE_BUFFER, data);
  ASSERT_TRUE(UpdateReadbackShadowCopies());

  glDeleteBuffers(1, &buffer);
  // Freed ids are only reused after a flush.
  glFinish();
  GLTestHelper::CheckGLError("no errors", __LINE__);

  GLuint buffer2 = 0;
  glGenBuffers(1, &buffer2);
  if (buffer2 != buffer) {
    GTEST_SKIP() << "test needs the deleted buffer id to be reused";
  }
  glBindBuffer(GL_COPY_WRITE_BUFFER, buffer2);

  // The new buffer has no storage, so the read is out of range. A stale shadow
  // copy would instead return the old contents without an error.
  std::array<uint8_t, 4> out = {};
  int misses_before = shadow_miss_count_;
  glGetBufferSubDataCHROMIUM(GL_COPY_WRITE_BUFFER, 0, out.size(), out.data());
  EXPECT_EQ(static_cast<GLenum>(GL_INVALID_VALUE), glGetError());
  EXPECT_EQ(misses_before, shadow_miss_count_);
  constexpr std::array<uint8_t, 4> kZeros = {};
  EXPECT_EQ(kZeros, out);
}

// Invalid targets have no cached binding on the client. They must reach the
// service, which reports the error, without tripping the shadow tracking.
TEST_F(GetBufferSubDataTest, InvalidTargetsReachService) {
  if (ShouldSkipTest()) {
    return;
  }
  constexpr GLenum kInvalidTarget = 0xDEAD;
  uint8_t out[4] = {};
  glBufferData(kInvalidTarget, sizeof(out), nullptr, GL_STATIC_DRAW);
  EXPECT_EQ(static_cast<GLenum>(GL_INVALID_ENUM), glGetError());
  glBufferData(kInvalidTarget, sizeof(out), nullptr, GL_STATIC_READ);
  EXPECT_EQ(static_cast<GLenum>(GL_INVALID_ENUM), glGetError());
  glGetBufferSubDataCHROMIUM(kInvalidTarget, 0, sizeof(out), out);
  EXPECT_EQ(static_cast<GLenum>(GL_INVALID_ENUM), glGetError());
}

// A zero-size read generates the service's errors, but must neither warn about
// a shadow miss nor consume the shadow copy, so a following read is still
// served from it.
TEST_F(GetBufferSubDataTest, ZeroSizeReadKeepsShadowCopy) {
  if (ShouldSkipTest()) {
    return;
  }
  constexpr size_t kSize = 64;
  auto data = MakeData<kSize>(1);

  CreateReadBuffer(GL_COPY_WRITE_BUFFER, data);
  ASSERT_TRUE(UpdateReadbackShadowCopies());

  uint8_t unused = 0;
  glGetBufferSubDataCHROMIUM(GL_COPY_WRITE_BUFFER, 0, 0, &unused);
  EXPECT_EQ(static_cast<GLenum>(GL_INVALID_OPERATION), glGetError());
  constexpr GLenum kInvalidTarget = 0xDEAD;
  glGetBufferSubDataCHROMIUM(kInvalidTarget, 0, 0, &unused);
  EXPECT_EQ(static_cast<GLenum>(GL_INVALID_ENUM), glGetError());
  EXPECT_EQ(0, shadow_miss_count_);
  ExpectShadowCopyContents(GL_COPY_WRITE_BUFFER, data);
}

// A read that exceeds the buffer must miss the shadow copy without a stall
// warning, report GL_INVALID_VALUE from the service, and leave the shadow copy
// usable.
TEST_F(GetBufferSubDataTest, OutOfRangeReadKeepsShadowCopy) {
  if (ShouldSkipTest()) {
    return;
  }
  constexpr size_t kSize = 64;
  auto data = MakeData<kSize>(1);

  CreateReadBuffer(GL_COPY_WRITE_BUFFER, data);
  ASSERT_TRUE(UpdateReadbackShadowCopies());

  std::array<uint8_t, 8> out = {};
  int misses_before = shadow_miss_count_;
  glGetBufferSubDataCHROMIUM(GL_COPY_WRITE_BUFFER, kSize - 4, out.size(),
                             out.data());
  EXPECT_EQ(static_cast<GLenum>(GL_INVALID_VALUE), glGetError());
  EXPECT_EQ(misses_before, shadow_miss_count_);

  ExpectShadowCopyContents(GL_COPY_WRITE_BUFFER, data);
}

}  // namespace gpu
