// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <algorithm>
#include <limits>
#include <string>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/no_destructor.h"
#include "base/numerics/safe_conversions.h"
#include "gpu/command_buffer/service/gles2_cmd_decoder.h"
#include "gpu/command_buffer/service/gles2_cmd_decoder_unittest.h"
#include "ui/gl/gl_bindings.h"

namespace gpu::gles2 {
namespace {

void GL_BINDING_CALL FailGenBuffersForAsyncReadPixels(GLsizei n,
                                                      GLuint* buffers) {
  if (n <= 0) {
    return;
  }
  // SAFETY: GL caller guarantees `buffers` points to `n` elements.
  std::ranges::fill(
      UNSAFE_BUFFERS(base::span(buffers, base::checked_cast<size_t>(n))), 0u);
}

}  // namespace

TEST_F(GLES3DecoderPassthroughTest, ReadPixelsBufferBound) {
  const GLsizei kWidth = 5;
  const GLsizei kHeight = 3;
  const GLint kBytesPerPixel = 4;
  GLint size = kWidth * kHeight * kBytesPerPixel;
  auto* result = GetSharedMemoryAs<cmds::ReadPixels::Result*>();
  uint32_t result_shm_id = shared_memory_id_;
  uint32_t result_shm_offset = kSharedMemoryOffset;
  uint32_t pixels_shm_id = shared_memory_id_;
  uint32_t pixels_shm_offset = kSharedMemoryOffset + sizeof(*result);

  GenHelper<cmds::GenBuffersImmediate>(kClientBufferId);
  DoBindBuffer(GL_PIXEL_PACK_BUFFER, kClientBufferId);
  DoBufferData(GL_PIXEL_PACK_BUFFER, size, nullptr, GL_STATIC_DRAW);

  cmds::ReadPixels cmd;
  cmd.Init(0, 0, kWidth, kHeight, GL_RGBA, GL_UNSIGNED_BYTE, pixels_shm_id,
           pixels_shm_offset, result_shm_id, result_shm_offset, false);
  result->success = 0;
  EXPECT_EQ(error::kInvalidArguments, ExecuteCmd(cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
}

TEST_F(GLES3DecoderPassthroughTest, ReadPixels2PixelPackBufferNoBufferBound) {
  const GLsizei kWidth = 5;
  const GLsizei kHeight = 3;

  cmds::ReadPixels cmd;
  cmd.Init(0, 0, kWidth, kHeight, GL_RGBA, GL_UNSIGNED_BYTE, 0, 0, 0, 0, false);
  EXPECT_EQ(error::kInvalidArguments, ExecuteCmd(cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
}

TEST_F(GLES3DecoderPassthroughTest, ReadPixels2PixelPackBuffer) {
  const GLsizei kWidth = 5;
  const GLsizei kHeight = 3;
  const GLint kBytesPerPixel = 4;
  GLint size = kWidth * kHeight * kBytesPerPixel;

  GenHelper<cmds::GenBuffersImmediate>(kClientBufferId);
  DoBindBuffer(GL_PIXEL_PACK_BUFFER, kClientBufferId);
  DoBufferData(GL_PIXEL_PACK_BUFFER, size, nullptr, GL_STATIC_DRAW);

  cmds::ReadPixels cmd;
  cmd.Init(0, 0, kWidth, kHeight, GL_RGBA, GL_UNSIGNED_BYTE, 0, 0, 0, 0, false);
  EXPECT_EQ(error::kNoError, ExecuteCmd(cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
}

// A client memory ReadPixels wider than the framebuffer is clipped by ANGLE,
// which then packs with the unclipped width as GL_PACK_ROW_LENGTH. A row pitch
// of >= 256MiB overflows the stride computation of known GLES drivers, so the
// decoder rejects it before it reaches ANGLE. crbug.com/591908983
TEST_F(GLES2DecoderPassthroughTest, ReadPixelsRejectsLargeRowPitch) {
  auto* result = GetSharedMemoryAs<cmds::ReadPixels::Result*>();
  uint32_t result_shm_id = shared_memory_id_;
  uint32_t result_shm_offset = kSharedMemoryOffset;
  uint32_t pixels_shm_id = shared_memory_id_;
  uint32_t pixels_shm_offset = kSharedMemoryOffset + sizeof(*result);

  struct {
    GLsizei width;
    GLenum format;
    GLenum type;
  } kCases[] = {
      // 0x10000000 bytes per row.
      {0x4000000, GL_RGBA, GL_UNSIGNED_BYTE},
      // 0x0FFFFFFF bytes per row, padded to 0x10000000 by GL_PACK_ALIGNMENT.
      {0x5555555, GL_RGB, GL_UNSIGNED_BYTE},
      // Overflows the row size computation.
      {std::numeric_limits<GLsizei>::max(), GL_RGBA, GL_UNSIGNED_BYTE},
      // GLES2Util cannot size this type, so it is assumed to be 16 bytes per
      // pixel: 0x10000000 bytes per row.
      {0x1000000, GL_BGRA_EXT, GL_UNSIGNED_SHORT_4_4_4_4_REV_EXT},
  };
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(testing::Message() << "width " << test_case.width);
    cmds::ReadPixels cmd;
    cmd.Init(0, 0, test_case.width, 2, test_case.format, test_case.type,
             pixels_shm_id, pixels_shm_offset, result_shm_id, result_shm_offset,
             false);
    result->success = 0;
    EXPECT_EQ(error::kNoError, ExecuteCmd(cmd));
    // GetGLError() reuses the result's shared memory, so check it first.
    EXPECT_EQ(0u, result->success);
    EXPECT_EQ(GL_INVALID_VALUE, GetGLError());
  }
}

// A row pitch just below the limit is not rejected by the decoder. The read
// still fails in ANGLE because the shared memory cannot hold it.
TEST_F(GLES2DecoderPassthroughTest, ReadPixelsAllowsRowPitchBelowLimit) {
  auto* result = GetSharedMemoryAs<cmds::ReadPixels::Result*>();
  uint32_t result_shm_id = shared_memory_id_;
  uint32_t result_shm_offset = kSharedMemoryOffset;
  uint32_t pixels_shm_id = shared_memory_id_;
  uint32_t pixels_shm_offset = kSharedMemoryOffset + sizeof(*result);

  // 0x0FFFFFF8 bytes per row.
  cmds::ReadPixels cmd;
  cmd.Init(0, 0, 0x3FFFFFE, 2, GL_RGBA, GL_UNSIGNED_BYTE, pixels_shm_id,
           pixels_shm_offset, result_shm_id, result_shm_offset, false);
  result->success = 0;
  EXPECT_EQ(error::kNoError, ExecuteCmd(cmd));
  // GetGLError() reuses the result's shared memory, so check it first.
  EXPECT_EQ(0u, result->success);
  EXPECT_EQ(GL_INVALID_OPERATION, GetGLError());
}

TEST_F(GLES3DecoderPassthroughTest, ReadPixelsAsyncRejectsLargeRowPitch) {
  auto* result = GetSharedMemoryAs<cmds::ReadPixels::Result*>();
  uint32_t result_shm_id = shared_memory_id_;
  uint32_t result_shm_offset = kSharedMemoryOffset;
  uint32_t pixels_shm_id = shared_memory_id_;
  uint32_t pixels_shm_offset = kSharedMemoryOffset + sizeof(*result);

  cmds::ReadPixels cmd;
  cmd.Init(0, 0, 0x4000000, 2, GL_RGBA, GL_UNSIGNED_BYTE, pixels_shm_id,
           pixels_shm_offset, result_shm_id, result_shm_offset, true);
  result->success = 0;
  EXPECT_EQ(error::kNoError, ExecuteCmd(cmd));
  // GetGLError() reuses the result's shared memory, so check it first.
  EXPECT_EQ(0u, result->success);
  EXPECT_EQ(GL_INVALID_VALUE, GetGLError());
  EXPECT_FALSE(GetDecoder()->HasMoreIdleWork());
  EXPECT_TRUE(GetPendingReadPixels().empty());
}

TEST_F(GLES2DecoderPassthroughTest, DiscardFramebufferEXTUnsupported) {
  const GLenum target = GL_FRAMEBUFFER;
  const GLsizei count = 1;
  const GLenum attachments[] = {GL_COLOR_EXT};
  auto& cmd = *GetImmediateAs<cmds::DiscardFramebufferEXTImmediate>();
  cmd.Init(target, count, attachments);
  EXPECT_EQ(error::kUnknownCommand,
            ExecuteImmediateCmd(cmd, sizeof(attachments)));
}

TEST_F(GLES2DecoderPassthroughTest, ReadPixelsOutOfRange) {
  const GLint kWidth = 5;
  const GLint kHeight = 3;
  const GLenum kFormat = GL_RGBA;

  // Set up GL objects for the read pixels with a known framebuffer size
  GenHelper<cmds::GenTexturesImmediate>(kClientTextureId);
  DoBindTexture(GL_TEXTURE_2D, kClientTextureId);
  DoTexImage2D(GL_TEXTURE_2D, 0, kFormat, kWidth, kHeight, 0, kFormat,
               GL_UNSIGNED_BYTE, 0, 0);
  GenHelper<cmds::GenFramebuffersImmediate>(kClientFramebufferId);
  DoBindFramebuffer(GL_FRAMEBUFFER, kClientFramebufferId);
  DoFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                         kClientTextureId, 0);

  // Put the resulting pixels and the result in shared memory
  auto* result = GetSharedMemoryAs<cmds::ReadPixels::Result*>();
  uint32_t result_shm_id = shared_memory_id_;
  uint32_t result_shm_offset = kSharedMemoryOffset;
  uint32_t pixels_shm_id = shared_memory_id_;
  uint32_t pixels_shm_offset = kSharedMemoryOffset + sizeof(*result);

  uint8_t* dest = reinterpret_cast<uint8_t*>(&UNSAFE_TODO(result[1]));

  // The test cases
  static struct {
    GLint x, y, w, h;
  } tests[] = {
      {
          -2, -1, 9, 5,
      },  // out of range on all sides
      {
          2, 1, 9, 5,
      },  // out of range on right, bottom
      {
          -7, -4, 9, 5,
      },  // out of range on left, top
      {
          0, -5, 9, 5,
      },  // completely off top
      {
          0, 3, 9, 5,
      },  // completely off bottom
      {
          -9, 0, 9, 5,
      },  // completely off left
      {
          5, 0, 9, 5,
      },  // completely off right
  };

  for (auto test : tests) {
    // Clear the readpixels buffer so that we can see which pixels have been
    // written
    UNSAFE_TODO(memset(dest, 0, 4 * test.w * test.h));

    cmds::ReadPixels cmd;
    cmd.Init(test.x, test.y, test.w, test.h, kFormat, GL_UNSIGNED_BYTE,
             pixels_shm_id, pixels_shm_offset, result_shm_id, result_shm_offset,
             false);
    result->success = 0;
    EXPECT_EQ(error::kNoError, ExecuteCmd(cmd));

    EXPECT_TRUE(result->success);

    // Check the Result has the correct metadata for what was read.
    GLint startx = std::max(test.x, 0);
    GLint endx = std::min(test.x + test.w, kWidth);
    GLint starty = std::max(test.y, 0);
    GLint endy = std::min(test.y + test.h, kHeight);

    // ReadPixelsRobustANGLE reports both 0 columns and 0 rows written
    // if either is 0.
    GLint deltax = endx - startx;
    GLint deltay = endy - starty;
    if (deltax == 0 || deltay == 0) {
      deltax = 0;
      deltay = 0;
    }
    EXPECT_EQ(result->row_length, deltax);
    EXPECT_EQ(result->num_rows, deltay);

    // Check each pixel and expect them to be non-zero if they were written. The
    // non-zero values are written by ANGLE's NULL backend to simulate the
    // memory that would be modified by the call.
    for (GLint dx = 0; dx < test.w; ++dx) {
      GLint x = test.x + dx;
      for (GLint dy = 0; dy < test.h; ++dy) {
        GLint y = test.y + dy;

        bool expect_written = 0 <= x && x < kWidth && 0 <= y && y < kHeight;
        for (GLint component = 0; component < 4; ++component) {
          uint8_t value = UNSAFE_TODO(dest[4 * (dy * test.w + dx) + component]);
          EXPECT_EQ(expect_written, value != 0)
              << x << " " << y << " " << value;
        }
      }
    }
  }
}

// With check_graphics_reset_status_after_readback enabled and no reset
// reported, the synchronous ReadPixels path must deliver results unchanged.
// The rejection leg requires a driver that latches a reset while the read is
// blocked and is exercised on-device; ANGLE's NULL backend cannot forge one.
class GLES2DecoderPassthroughResetCheckTest
    : public GLES2DecoderPassthroughTest {
 public:
  GLES2DecoderPassthroughResetCheckTest() {
    workarounds_for_test_.check_graphics_reset_status_after_readback = true;
  }
};

// Tests that the passthrough ReadPixels path delivers results normally with
// `check_graphics_reset_status_after_readback` enabled on a healthy driver.
TEST_F(GLES2DecoderPassthroughResetCheckTest,
       ReadPixelsWithResetCheckWorkaroundDeliversResult) {
  auto* result = GetSharedMemoryAs<cmds::ReadPixels::Result*>();
  uint32_t result_shm_id = shared_memory_id_;
  uint32_t result_shm_offset = kSharedMemoryOffset;
  uint32_t pixels_shm_id = shared_memory_id_;
  uint32_t pixels_shm_offset = kSharedMemoryOffset + sizeof(*result);
  // SAFETY: shared memory extends past Result by at least the 4-byte pixel.
  base::span<uint8_t> dest =
      UNSAFE_BUFFERS(base::span(reinterpret_cast<uint8_t*>(result + 1), 4u));

  cmds::ClearColor clear_color_cmd;
  clear_color_cmd.Init(0.0f, 1.0f, 0.0f, 1.0f);
  EXPECT_EQ(error::kNoError, ExecuteCmd(clear_color_cmd));
  cmds::Clear clear_cmd;
  clear_cmd.Init(GL_COLOR_BUFFER_BIT);
  EXPECT_EQ(error::kNoError, ExecuteCmd(clear_cmd));

  // Sentinel bytes; the NULL backend overwrites in-bounds readback bytes
  // with a constant non-zero value (see FramebufferNULL::readPixels).
  std::ranges::fill(dest, 1);

  cmds::ReadPixels cmd;
  cmd.Init(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixels_shm_id,
           pixels_shm_offset, result_shm_id, result_shm_offset, false);
  result->success = 0;
  EXPECT_EQ(error::kNoError, ExecuteCmd(cmd));
  EXPECT_TRUE(result->success);
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  EXPECT_FALSE(GetDecoder()->WasContextLost());
  for (int i = 0; i < 4; ++i) {
    EXPECT_EQ(42u, dest[i]) << "readback byte " << i << " not delivered";
  }
}

TEST_F(GLES3DecoderPassthroughTest, ReadPixelsAsync) {
  auto* result = GetSharedMemoryAs<cmds::ReadPixels::Result*>();
  const GLsizei kWidth = 4;
  const GLsizei kHeight = 4;
  uint32_t result_shm_id = shared_memory_id_;
  uint32_t result_shm_offset = kSharedMemoryOffset;
  uint32_t pixels_shm_id = shared_memory_id_;
  uint32_t pixels_shm_offset = kSharedMemoryOffset + sizeof(*result);

  cmds::ReadPixels read_pixels_cmd;
  read_pixels_cmd.Init(0, 0, kWidth, kHeight, GL_RGBA, GL_UNSIGNED_BYTE,
                       pixels_shm_id, pixels_shm_offset, result_shm_id,
                       result_shm_offset, true);
  result->success = 0;

  EXPECT_EQ(error::kNoError, ExecuteCmd(read_pixels_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  EXPECT_TRUE(GetDecoder()->HasMoreIdleWork());

  {
    // Verify internals of pending read pixels
    const auto& all_pending_read_pixels = GetPendingReadPixels();
    EXPECT_EQ(1u, all_pending_read_pixels.size());

    const auto& pending_read_pixels = all_pending_read_pixels.front();
    EXPECT_NE(nullptr, pending_read_pixels.fence);
    EXPECT_EQ(pixels_shm_id, pending_read_pixels.pixels_shm_id);
    EXPECT_EQ(pixels_shm_offset, pending_read_pixels.pixels_shm_offset);
    EXPECT_EQ(result_shm_offset, pending_read_pixels.result_shm_offset);
    EXPECT_EQ(result_shm_id, pending_read_pixels.result_shm_id);
    EXPECT_NE(0u, pending_read_pixels.buffer_service_id);
    EXPECT_TRUE(pending_read_pixels.waiting_async_pack_queries.empty());
  }

  cmds::Finish finish_cmd;
  finish_cmd.Init();
  EXPECT_EQ(error::kNoError, ExecuteCmd(finish_cmd));
  EXPECT_FALSE(GetDecoder()->HasMoreIdleWork());
  EXPECT_TRUE(GetPendingReadPixels().empty());
}

TEST_F(GLES3DecoderPassthroughTest, ReadPixelsAsyncSkippedIfPBOBound) {
  auto* result = GetSharedMemoryAs<cmds::ReadPixels::Result*>();
  const GLsizei kWidth = 4;
  const GLsizei kHeight = 4;
  uint32_t result_shm_id = shared_memory_id_;
  uint32_t result_shm_offset = kSharedMemoryOffset;

  GenHelper<cmds::GenBuffersImmediate>(kClientBufferId);
  cmds::BindBuffer bind_cmd;
  bind_cmd.Init(GL_PIXEL_PACK_BUFFER, kClientBufferId);
  EXPECT_EQ(error::kNoError, ExecuteCmd(bind_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());

  cmds::BufferData buffer_data_cmd;
  size_t read_pixels_result_size = kWidth * kHeight * 4;
  buffer_data_cmd.Init(GL_PIXEL_PACK_BUFFER, read_pixels_result_size, 0, 0,
                       GL_STREAM_DRAW);
  EXPECT_EQ(error::kNoError, ExecuteCmd(buffer_data_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());

  // Check that there is no idle work to do when a PBO is already bound and that
  // the ReadPixel succeeded
  cmds::ReadPixels read_pixels_cmd;
  read_pixels_cmd.Init(0, 0, kWidth, kHeight, GL_RGBA, GL_UNSIGNED_BYTE, 0, 0,
                       result_shm_id, result_shm_offset, true);
  result->success = 0;
  EXPECT_EQ(error::kNoError, ExecuteCmd(read_pixels_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  EXPECT_FALSE(GetDecoder()->HasMoreIdleWork());
}

TEST_F(GLES3DecoderPassthroughTest, ReadPixelsAsyncModifyCommand) {
  size_t shm_size = 0;
  auto* result =
      GetSharedMemoryAsWithSize<cmds::ReadPixels::Result*>(&shm_size);
  const GLsizei kWidth = 4;
  const GLsizei kHeight = 4;
  uint32_t result_shm_id = shared_memory_id_;
  uint32_t result_shm_offset = kSharedMemoryOffset;
  uint32_t pixels_shm_id = shared_memory_id_;
  uint32_t pixels_shm_offset = kSharedMemoryOffset + sizeof(*result);

  size_t pixels_memory_size = shm_size - 1;
  char* pixels = reinterpret_cast<char*>(UNSAFE_TODO(result + 1));

  constexpr char kDummyValue = 11;
  size_t read_pixels_result_size = kWidth * kHeight * 4;
  EXPECT_GT(pixels_memory_size, read_pixels_result_size);
  UNSAFE_TODO(memset(pixels, kDummyValue, pixels_memory_size));

  cmds::ReadPixels read_pixels_cmd;
  read_pixels_cmd.Init(0, 0, kWidth, kHeight, GL_RGBA, GL_UNSIGNED_BYTE,
                       pixels_shm_id, pixels_shm_offset, result_shm_id,
                       result_shm_offset, true);
  result->success = 0;

  EXPECT_EQ(error::kNoError, ExecuteCmd(read_pixels_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  EXPECT_TRUE(GetDecoder()->HasMoreIdleWork());

  // Change command after ReadPixels issued, but before we finish the read,
  // should have no impact.
  read_pixels_cmd.Init(1, 2, 6, 7, GL_RGB, GL_UNSIGNED_SHORT, pixels_shm_id,
                       pixels_shm_offset, result_shm_id, result_shm_offset,
                       false);

  cmds::Finish finish_cmd;
  finish_cmd.Init();
  EXPECT_EQ(error::kNoError, ExecuteCmd(finish_cmd));
  EXPECT_FALSE(GetDecoder()->HasMoreIdleWork());
  EXPECT_TRUE(GetPendingReadPixels().empty());

  // Validate that only the correct bytes of pixels have been written to.
  for (size_t i = 0; i < pixels_memory_size; i++) {
    // ANGLE's null context always returns 42 for all pixel bytes for ReadPixels
    // calls.
    constexpr char kReadPixelsValue = 42;
    char expected_value =
        i < read_pixels_result_size ? kReadPixelsValue : kDummyValue;
    UNSAFE_TODO(EXPECT_EQ(expected_value, pixels[i]));
  }
}

TEST_F(GLES3DecoderPassthroughTest, ReadPixelsAsyncChangePackAlignment) {
  size_t shm_size = 0;
  auto* result =
      GetSharedMemoryAsWithSize<cmds::ReadPixels::Result*>(&shm_size);
  const GLsizei kWidth = 4;
  const GLsizei kHeight = 4;
  uint32_t result_shm_id = shared_memory_id_;
  uint32_t result_shm_offset = kSharedMemoryOffset;
  uint32_t pixels_shm_id = shared_memory_id_;
  uint32_t pixels_shm_offset = kSharedMemoryOffset + sizeof(*result);

  size_t pixels_memory_size = shm_size - 1;
  char* pixels = reinterpret_cast<char*>(UNSAFE_TODO(result + 1));

  constexpr char kDummyValue = 11;
  size_t read_pixels_result_size = kWidth * kHeight * 4;
  EXPECT_GT(pixels_memory_size, read_pixels_result_size);
  UNSAFE_TODO(memset(pixels, kDummyValue, pixels_memory_size));

  cmds::ReadPixels read_pixels_cmd;
  read_pixels_cmd.Init(0, 0, kWidth, kHeight, GL_RGBA, GL_UNSIGNED_BYTE,
                       pixels_shm_id, pixels_shm_offset, result_shm_id,
                       result_shm_offset, true);
  result->success = 0;

  EXPECT_EQ(error::kNoError, ExecuteCmd(read_pixels_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  EXPECT_TRUE(GetDecoder()->HasMoreIdleWork());

  cmds::PixelStorei pixel_store_i_cmd;
  pixel_store_i_cmd.Init(GL_PACK_ALIGNMENT, 8);
  EXPECT_EQ(error::kNoError, ExecuteCmd(pixel_store_i_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());

  cmds::Finish finish_cmd;
  finish_cmd.Init();
  EXPECT_EQ(error::kNoError, ExecuteCmd(finish_cmd));
  EXPECT_FALSE(GetDecoder()->HasMoreIdleWork());
  EXPECT_TRUE(GetPendingReadPixels().empty());

  // Validate that only the correct bytes of pixels have been written to.
  for (size_t i = 0; i < pixels_memory_size; i++) {
    // ANGLE's null context always returns 42 for all pixel bytes for ReadPixels
    // calls.
    constexpr char kReadPixelsValue = 42;
    char expected_value =
        i < read_pixels_result_size ? kReadPixelsValue : kDummyValue;
    UNSAFE_TODO(EXPECT_EQ(expected_value, pixels[i]));
  }
}

TEST_F(GLES2DecoderPassthroughTest, ReadPixelsAsyncError) {
  auto* result = GetSharedMemoryAs<cmds::ReadPixels::Result*>();
  const GLsizei kWidth = 4;
  const GLsizei kHeight = 4;
  uint32_t result_shm_id = shared_memory_id_;
  uint32_t result_shm_offset = kSharedMemoryOffset;
  uint32_t pixels_shm_id = shared_memory_id_;
  uint32_t pixels_shm_offset = kSharedMemoryOffset + sizeof(*result);

  // Provide parameters that will cause glReadPixels to fail with
  // GL_INVALID_OPERATION
  cmds::ReadPixels cmd;
  cmd.Init(0, 0, kWidth, kHeight, GL_RGBA, GL_UNSIGNED_SHORT, pixels_shm_id,
           pixels_shm_offset, result_shm_id, result_shm_offset, true);
  result->success = 0;
  EXPECT_EQ(error::kNoError, ExecuteCmd(cmd));
  EXPECT_EQ(GL_INVALID_OPERATION, GetGLError());
  EXPECT_FALSE(GetDecoder()->HasMoreIdleWork());
  EXPECT_TRUE(GetPendingReadPixels().empty());
}

TEST_F(GLES2DecoderPassthroughTest,
       RenderbufferStorageMultisampleEXTNotSupported) {
  DoBindRenderbuffer(GL_RENDERBUFFER, kClientRenderbufferId);
  // GL_EXT_framebuffer_multisample uses RenderbufferStorageMultisampleCHROMIUM.
  cmds::RenderbufferStorageMultisampleEXT cmd;
  cmd.Init(GL_RENDERBUFFER, 1, GL_RGBA4, 1, 1);
  EXPECT_EQ(error::kUnknownCommand, ExecuteCmd(cmd));
}

TEST_F(GLES2DecoderPassthroughTest,
       GetFramebufferAttachmentParameterivWithRenderbuffer) {
  GenHelper<cmds::GenFramebuffersImmediate>(kClientFramebufferId);
  DoBindFramebuffer(GL_FRAMEBUFFER, kClientFramebufferId);
  GenHelper<cmds::GenRenderbuffersImmediate>(kClientRenderbufferId);
  DoBindRenderbuffer(GL_RENDERBUFFER, kClientRenderbufferId);
  DoFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                            GL_RENDERBUFFER, kClientRenderbufferId);

  auto* result =
      static_cast<cmds::GetFramebufferAttachmentParameteriv::Result*>(
          shared_memory_address_);
  result->size = 0;
  const GLint* result_value = result->GetData();

  cmds::GetFramebufferAttachmentParameteriv cmd;
  cmd.Init(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
           GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, shared_memory_id_,
           shared_memory_offset_);
  EXPECT_EQ(error::kNoError, ExecuteCmd(cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  EXPECT_EQ(kClientRenderbufferId, static_cast<GLuint>(*result_value));
}

TEST_F(GLES2DecoderPassthroughTest,
       GetFramebufferAttachmentParameterivWithTexture) {
  GenHelper<cmds::GenFramebuffersImmediate>(kClientFramebufferId);
  DoBindFramebuffer(GL_FRAMEBUFFER, kClientFramebufferId);
  GenHelper<cmds::GenTexturesImmediate>(kClientTextureId);
  DoBindTexture(GL_TEXTURE_2D, kClientTextureId);
  DoFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                         kClientTextureId, 0);

  auto* result =
      static_cast<cmds::GetFramebufferAttachmentParameteriv::Result*>(
          shared_memory_address_);
  result->size = 0;
  const GLint* result_value = result->GetData();

  cmds::GetFramebufferAttachmentParameteriv cmd;
  cmd.Init(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
           GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, shared_memory_id_,
           shared_memory_offset_);
  EXPECT_EQ(error::kNoError, ExecuteCmd(cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  EXPECT_EQ(kClientTextureId, static_cast<GLuint>(*result_value));
}

class GLES2WebGLDecoderPassthroughSubimageTest
    : public GLES2WebGLDecoderPassthroughTest {
 public:
  void SetUp() override {
    GLES2WebGLDecoderPassthroughTest::SetUp();
    pack_row_length_ = 0;
    pack_skip_pixels_ = 0;
    pack_skip_rows_ = 0;
    read_pixels_observed_row_length_ = -1;
    read_pixels_observed_skip_pixels_ = -1;
    read_pixels_observed_skip_rows_ = -1;
    read_pixels_called_ = false;
    unpack_row_length_ = 0;
    unpack_skip_pixels_ = 0;
    unpack_skip_rows_ = 0;
    tex_image_observed_row_length_ = -1;
    tex_image_observed_skip_pixels_ = -1;
    tex_image_observed_skip_rows_ = -1;
    tex_image_called_ = false;

    gl::g_current_gl_context->glRequestExtensionANGLEFn(
        "GL_NV_pixel_buffer_object");
    gl::g_current_gl_context->glRequestExtensionANGLEFn(
        "GL_EXT_map_buffer_range");
    gl::g_current_gl_context->glRequestExtensionANGLEFn("GL_OES_mapbuffer");
    gl::GLContext::GetCurrent()->ReinitializeDynamicBindings();

    prev_get_string_fn_ = gl::g_current_gl_driver->fn.glGetStringFn;
    gl::g_current_gl_driver->fn.glGetStringFn =
        &GLES2WebGLDecoderPassthroughSubimageTest::OnGetString;
    prev_get_integerv_fn_ = gl::g_current_gl_driver->fn.glGetIntegervFn;
    gl::g_current_gl_driver->fn.glGetIntegervFn =
        &GLES2WebGLDecoderPassthroughSubimageTest::OnGetIntegerv;
    prev_pixel_storei_fn_ = gl::g_current_gl_driver->fn.glPixelStoreiFn;
    gl::g_current_gl_driver->fn.glPixelStoreiFn =
        &GLES2WebGLDecoderPassthroughSubimageTest::OnPixelStorei;
    prev_read_pixels_robust_angle_fn_ =
        gl::g_current_gl_driver->fn.glReadPixelsRobustANGLEFn;
    gl::g_current_gl_driver->fn.glReadPixelsRobustANGLEFn =
        &GLES2WebGLDecoderPassthroughSubimageTest::OnReadPixelsRobustANGLE;
    prev_read_pixels_fn_ = gl::g_current_gl_driver->fn.glReadPixelsFn;
    gl::g_current_gl_driver->fn.glReadPixelsFn =
        &GLES2WebGLDecoderPassthroughSubimageTest::OnReadPixels;
    prev_tex_image_2d_robust_angle_fn_ =
        gl::g_current_gl_driver->fn.glTexImage2DRobustANGLEFn;
    gl::g_current_gl_driver->fn.glTexImage2DRobustANGLEFn =
        &GLES2WebGLDecoderPassthroughSubimageTest::OnTexImage2DRobustANGLE;
    prev_tex_sub_image_2d_robust_angle_fn_ =
        gl::g_current_gl_driver->fn.glTexSubImage2DRobustANGLEFn;
    gl::g_current_gl_driver->fn.glTexSubImage2DRobustANGLEFn =
        &GLES2WebGLDecoderPassthroughSubimageTest::OnTexSubImage2DRobustANGLE;

    GetDecoder()->ForceReinitializeFeatureInfoForTesting();
    feature_info()->ForceReinitialize();
  }

  void TearDown() override {
    gl::g_current_gl_driver->fn.glGetStringFn = prev_get_string_fn_;
    gl::g_current_gl_driver->fn.glGetIntegervFn = prev_get_integerv_fn_;
    gl::g_current_gl_driver->fn.glPixelStoreiFn = prev_pixel_storei_fn_;
    gl::g_current_gl_driver->fn.glReadPixelsRobustANGLEFn =
        prev_read_pixels_robust_angle_fn_;
    gl::g_current_gl_driver->fn.glReadPixelsFn = prev_read_pixels_fn_;
    gl::g_current_gl_driver->fn.glTexImage2DRobustANGLEFn =
        prev_tex_image_2d_robust_angle_fn_;
    gl::g_current_gl_driver->fn.glTexSubImage2DRobustANGLEFn =
        prev_tex_sub_image_2d_robust_angle_fn_;
    prev_get_string_fn_ = nullptr;
    prev_get_integerv_fn_ = nullptr;
    prev_pixel_storei_fn_ = nullptr;
    prev_read_pixels_robust_angle_fn_ = nullptr;
    prev_read_pixels_fn_ = nullptr;
    prev_tex_image_2d_robust_angle_fn_ = nullptr;
    prev_tex_sub_image_2d_robust_angle_fn_ = nullptr;
    GLES2WebGLDecoderPassthroughTest::TearDown();
  }

 protected:
  static const GLubyte* GL_BINDING_CALL OnGetString(GLenum name) {
    const GLubyte* str = prev_get_string_fn_(name);
    if (name == GL_EXTENSIONS) {
      static base::NoDestructor<std::string> extensions;
      *extensions = str ? reinterpret_cast<const char*>(str) : "";
      *extensions += " GL_NV_pack_subimage GL_EXT_unpack_subimage";
      return reinterpret_cast<const GLubyte*>(extensions->c_str());
    }
    return str;
  }

  static void GL_BINDING_CALL OnGetIntegerv(GLenum pname, GLint* params) {
    switch (pname) {
      case GL_PACK_ROW_LENGTH:
        *params = pack_row_length_;
        return;
      case GL_PACK_SKIP_PIXELS:
        *params = pack_skip_pixels_;
        return;
      case GL_PACK_SKIP_ROWS:
        *params = pack_skip_rows_;
        return;
      case GL_UNPACK_ROW_LENGTH:
        *params = unpack_row_length_;
        return;
      case GL_UNPACK_SKIP_PIXELS:
        *params = unpack_skip_pixels_;
        return;
      case GL_UNPACK_SKIP_ROWS:
        *params = unpack_skip_rows_;
        return;
      default:
        prev_get_integerv_fn_(pname, params);
        return;
    }
  }

  static void GL_BINDING_CALL OnPixelStorei(GLenum pname, GLint param) {
    switch (pname) {
      case GL_PACK_ROW_LENGTH:
        pack_row_length_ = param;
        return;
      case GL_PACK_SKIP_PIXELS:
        pack_skip_pixels_ = param;
        return;
      case GL_PACK_SKIP_ROWS:
        pack_skip_rows_ = param;
        return;
      case GL_UNPACK_ROW_LENGTH:
        unpack_row_length_ = param;
        return;
      case GL_UNPACK_SKIP_PIXELS:
        unpack_skip_pixels_ = param;
        return;
      case GL_UNPACK_SKIP_ROWS:
        unpack_skip_rows_ = param;
        return;
      default:
        prev_pixel_storei_fn_(pname, param);
        return;
    }
  }

  static void GL_BINDING_CALL OnReadPixelsRobustANGLE(GLint x,
                                                      GLint y,
                                                      GLsizei width,
                                                      GLsizei height,
                                                      GLenum format,
                                                      GLenum type,
                                                      GLsizei buf_size,
                                                      GLsizei* length,
                                                      GLsizei* columns,
                                                      GLsizei* rows,
                                                      void* pixels) {
    read_pixels_called_ = true;
    read_pixels_observed_row_length_ = pack_row_length_;
    read_pixels_observed_skip_pixels_ = pack_skip_pixels_;
    read_pixels_observed_skip_rows_ = pack_skip_rows_;
    prev_read_pixels_robust_angle_fn_(x, y, width, height, format, type,
                                      buf_size, length, columns, rows, pixels);
  }

  static void GL_BINDING_CALL OnReadPixels(GLint x,
                                           GLint y,
                                           GLsizei width,
                                           GLsizei height,
                                           GLenum format,
                                           GLenum type,
                                           void* pixels) {
    read_pixels_called_ = true;
    read_pixels_observed_row_length_ = pack_row_length_;
    read_pixels_observed_skip_pixels_ = pack_skip_pixels_;
    read_pixels_observed_skip_rows_ = pack_skip_rows_;
    prev_read_pixels_fn_(x, y, width, height, format, type, pixels);
  }

  static void GL_BINDING_CALL OnTexImage2DRobustANGLE(GLenum target,
                                                      GLint level,
                                                      GLint internalformat,
                                                      GLsizei width,
                                                      GLsizei height,
                                                      GLint border,
                                                      GLenum format,
                                                      GLenum type,
                                                      GLsizei buf_size,
                                                      const void* pixels) {
    tex_image_called_ = true;
    tex_image_observed_row_length_ = unpack_row_length_;
    tex_image_observed_skip_pixels_ = unpack_skip_pixels_;
    tex_image_observed_skip_rows_ = unpack_skip_rows_;
    prev_tex_image_2d_robust_angle_fn_(target, level, internalformat, width,
                                       height, border, format, type, buf_size,
                                       pixels);
  }

  static void GL_BINDING_CALL OnTexSubImage2DRobustANGLE(GLenum target,
                                                         GLint level,
                                                         GLint xoffset,
                                                         GLint yoffset,
                                                         GLsizei width,
                                                         GLsizei height,
                                                         GLenum format,
                                                         GLenum type,
                                                         GLsizei buf_size,
                                                         const void* pixels) {
    tex_image_called_ = true;
    tex_image_observed_row_length_ = unpack_row_length_;
    tex_image_observed_skip_pixels_ = unpack_skip_pixels_;
    tex_image_observed_skip_rows_ = unpack_skip_rows_;
    prev_tex_sub_image_2d_robust_angle_fn_(target, level, xoffset, yoffset,
                                           width, height, format, type,
                                           buf_size, pixels);
  }

  inline static gl::glGetStringProc prev_get_string_fn_ = nullptr;
  inline static gl::glGetIntegervProc prev_get_integerv_fn_ = nullptr;
  inline static gl::glPixelStoreiProc prev_pixel_storei_fn_ = nullptr;
  inline static gl::glReadPixelsRobustANGLEProc
      prev_read_pixels_robust_angle_fn_ = nullptr;
  inline static gl::glReadPixelsProc prev_read_pixels_fn_ = nullptr;
  inline static gl::glTexImage2DRobustANGLEProc
      prev_tex_image_2d_robust_angle_fn_ = nullptr;
  inline static gl::glTexSubImage2DRobustANGLEProc
      prev_tex_sub_image_2d_robust_angle_fn_ = nullptr;
  inline static GLint pack_row_length_ = 0;
  inline static GLint pack_skip_pixels_ = 0;
  inline static GLint pack_skip_rows_ = 0;
  inline static GLint read_pixels_observed_row_length_ = -1;
  inline static GLint read_pixels_observed_skip_pixels_ = -1;
  inline static GLint read_pixels_observed_skip_rows_ = -1;
  inline static bool read_pixels_called_ = false;
  inline static GLint unpack_row_length_ = 0;
  inline static GLint unpack_skip_pixels_ = 0;
  inline static GLint unpack_skip_rows_ = 0;
  inline static GLint tex_image_observed_row_length_ = -1;
  inline static GLint tex_image_observed_skip_pixels_ = -1;
  inline static GLint tex_image_observed_skip_rows_ = -1;
  inline static bool tex_image_called_ = false;
};

TEST_F(GLES2WebGLDecoderPassthroughSubimageTest,
       ReadPixelsResetsPackSubimageState) {
  ASSERT_FALSE(GetDecoder()->GetFeatureInfo()->gl_version_info().is_es3);
  ASSERT_TRUE(GetDecoder()->GetFeatureInfo()->feature_flags().nv_pack_subimage);

  constexpr GLsizei kWidth = 4;
  constexpr GLsizei kHeight = 2;
  constexpr GLint kLargeRowLength = 0x7FFFFFC;
  constexpr GLint kSkipPixels = 4;
  constexpr GLint kSkipRows = 2;
  constexpr GLint kBytesPerPixel = 4;

  cmds::PixelStorei pixel_store_cmd;
  pixel_store_cmd.Init(GL_PACK_ROW_LENGTH, kLargeRowLength);
  EXPECT_EQ(error::kNoError, ExecuteCmd(pixel_store_cmd));
  pixel_store_cmd.Init(GL_PACK_SKIP_PIXELS, kSkipPixels);
  EXPECT_EQ(error::kNoError, ExecuteCmd(pixel_store_cmd));
  pixel_store_cmd.Init(GL_PACK_SKIP_ROWS, kSkipRows);
  EXPECT_EQ(error::kNoError, ExecuteCmd(pixel_store_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  EXPECT_EQ(kLargeRowLength, pack_row_length_);
  EXPECT_EQ(kSkipPixels, pack_skip_pixels_);
  EXPECT_EQ(kSkipRows, pack_skip_rows_);

  auto* result = GetSharedMemoryAs<cmds::ReadPixels::Result*>();
  uint32_t result_shm_id = shared_memory_id_;
  uint32_t result_shm_offset = kSharedMemoryOffset;
  uint32_t pixels_shm_id = shared_memory_id_;
  uint32_t pixels_shm_offset = kSharedMemoryOffset + sizeof(*result);

  cmds::ReadPixels cmd;
  cmd.Init(0, 0, kWidth, kHeight, GL_RGBA, GL_UNSIGNED_BYTE, pixels_shm_id,
           pixels_shm_offset, result_shm_id, result_shm_offset, false);
  result->success = 0;
  EXPECT_EQ(error::kNoError, ExecuteCmd(cmd));
  EXPECT_TRUE(result->success);
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  EXPECT_TRUE(read_pixels_called_);
  EXPECT_EQ(0, read_pixels_observed_row_length_);
  EXPECT_EQ(0, read_pixels_observed_skip_pixels_);
  EXPECT_EQ(0, read_pixels_observed_skip_rows_);
  EXPECT_EQ(kLargeRowLength, pack_row_length_);
  EXPECT_EQ(kSkipPixels, pack_skip_pixels_);
  EXPECT_EQ(kSkipRows, pack_skip_rows_);

  // When a pixel pack buffer is bound, client pack subimage state must be
  // preserved during ReadPixels rather than reset to 0.
  constexpr GLint kPboRowLength = 16;
  pixel_store_cmd.Init(GL_PACK_ROW_LENGTH, kPboRowLength);
  EXPECT_EQ(error::kNoError, ExecuteCmd(pixel_store_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());

  read_pixels_called_ = false;
  read_pixels_observed_row_length_ = -1;
  read_pixels_observed_skip_pixels_ = -1;
  read_pixels_observed_skip_rows_ = -1;
  GenHelper<cmds::GenBuffersImmediate>(kClientBufferId);
  DoBindBuffer(GL_PIXEL_PACK_BUFFER, kClientBufferId);
  DoBufferData(GL_PIXEL_PACK_BUFFER,
               kPboRowLength * (kHeight + kSkipRows) * kBytesPerPixel, nullptr,
               GL_STATIC_DRAW);

  cmds::ReadPixels pbo_cmd;
  pbo_cmd.Init(0, 0, kWidth, kHeight, GL_RGBA, GL_UNSIGNED_BYTE, 0, 0, 0, 0,
               false);
  EXPECT_EQ(error::kNoError, ExecuteCmd(pbo_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  EXPECT_TRUE(read_pixels_called_);
  EXPECT_EQ(kPboRowLength, read_pixels_observed_row_length_);
  EXPECT_EQ(kSkipPixels, read_pixels_observed_skip_pixels_);
  EXPECT_EQ(kSkipRows, read_pixels_observed_skip_rows_);
  EXPECT_EQ(kPboRowLength, pack_row_length_);
  EXPECT_EQ(kSkipPixels, pack_skip_pixels_);
  EXPECT_EQ(kSkipRows, pack_skip_rows_);
}

TEST_F(GLES2WebGLDecoderPassthroughSubimageTest,
       ReadPixelsAsyncResetsPackSubimageState) {
  ASSERT_FALSE(GetDecoder()->GetFeatureInfo()->gl_version_info().is_es3);
  ASSERT_TRUE(GetDecoder()->GetFeatureInfo()->feature_flags().nv_pack_subimage);

  constexpr GLint kLargeRowLength = 0x7FFFFFC;
  constexpr GLint kSkipPixels = 4;
  constexpr GLint kSkipRows = 2;

  cmds::PixelStorei pixel_store_cmd;
  pixel_store_cmd.Init(GL_PACK_ROW_LENGTH, kLargeRowLength);
  EXPECT_EQ(error::kNoError, ExecuteCmd(pixel_store_cmd));
  pixel_store_cmd.Init(GL_PACK_SKIP_PIXELS, kSkipPixels);
  EXPECT_EQ(error::kNoError, ExecuteCmd(pixel_store_cmd));
  pixel_store_cmd.Init(GL_PACK_SKIP_ROWS, kSkipRows);
  EXPECT_EQ(error::kNoError, ExecuteCmd(pixel_store_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  EXPECT_EQ(kLargeRowLength, pack_row_length_);
  EXPECT_EQ(kSkipPixels, pack_skip_pixels_);
  EXPECT_EQ(kSkipRows, pack_skip_rows_);

  auto* result = GetSharedMemoryAs<cmds::ReadPixels::Result*>();
  uint32_t result_shm_id = shared_memory_id_;
  uint32_t result_shm_offset = kSharedMemoryOffset;
  uint32_t pixels_shm_id = shared_memory_id_;
  uint32_t pixels_shm_offset = kSharedMemoryOffset + sizeof(*result);

  cmds::ReadPixels read_pixels_cmd;
  read_pixels_cmd.Init(0, 0, 4, 2, GL_RGBA, GL_UNSIGNED_BYTE, pixels_shm_id,
                       pixels_shm_offset, result_shm_id, result_shm_offset,
                       true);
  result->success = 0;
  EXPECT_EQ(error::kNoError, ExecuteCmd(read_pixels_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  EXPECT_TRUE(GetDecoder()->HasMoreIdleWork());
  EXPECT_TRUE(read_pixels_called_);
  EXPECT_EQ(0, read_pixels_observed_row_length_);
  EXPECT_EQ(0, read_pixels_observed_skip_pixels_);
  EXPECT_EQ(0, read_pixels_observed_skip_rows_);
  EXPECT_EQ(kLargeRowLength, pack_row_length_);
  EXPECT_EQ(kSkipPixels, pack_skip_pixels_);
  EXPECT_EQ(kSkipRows, pack_skip_rows_);

  result->success = 0;
  cmds::Finish finish_cmd;
  finish_cmd.Init();
  EXPECT_EQ(error::kNoError, ExecuteCmd(finish_cmd));
  EXPECT_TRUE(result->success);
  EXPECT_FALSE(GetDecoder()->HasMoreIdleWork());
  EXPECT_TRUE(GetPendingReadPixels().empty());
  EXPECT_EQ(GL_NO_ERROR, GetGLError());

  // When pixels_shm_offset == kSharedBufferSize, GetSharedMemoryAndSizeAs
  // returns a non-null end-of-buffer pointer with bufsize == 0. Async
  // ReadPixels into the internal staging PBO must still reset pack subimage
  // state to (0, 0, 0) and restore client state afterward.
  read_pixels_called_ = false;
  read_pixels_observed_row_length_ = -1;
  read_pixels_observed_skip_pixels_ = -1;
  read_pixels_observed_skip_rows_ = -1;
  result->success = 0;
  read_pixels_cmd.Init(0, 0, 4, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixels_shm_id,
                       static_cast<uint32_t>(kSharedBufferSize), result_shm_id,
                       result_shm_offset, true);
  EXPECT_EQ(error::kNoError, ExecuteCmd(read_pixels_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  EXPECT_TRUE(GetDecoder()->HasMoreIdleWork());
  EXPECT_TRUE(read_pixels_called_);
  EXPECT_EQ(0, read_pixels_observed_row_length_);
  EXPECT_EQ(0, read_pixels_observed_skip_pixels_);
  EXPECT_EQ(0, read_pixels_observed_skip_rows_);
  EXPECT_EQ(kLargeRowLength, pack_row_length_);
  EXPECT_EQ(kSkipPixels, pack_skip_pixels_);
  EXPECT_EQ(kSkipRows, pack_skip_rows_);

  EXPECT_EQ(error::kNoError, ExecuteCmd(finish_cmd));
  EXPECT_EQ(0u, result->success);
  EXPECT_FALSE(GetDecoder()->HasMoreIdleWork());
  EXPECT_TRUE(GetPendingReadPixels().empty());
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
}

TEST_F(GLES2WebGLDecoderPassthroughSubimageTest,
       TexImage2DAndSubImage2DResetUnpackSubimage) {
  ASSERT_FALSE(GetDecoder()->GetFeatureInfo()->gl_version_info().is_es3);
  ASSERT_TRUE(
      GetDecoder()->GetFeatureInfo()->feature_flags().ext_unpack_subimage);

  constexpr GLsizei kWidth = 2;
  constexpr GLsizei kHeight = 2;
  constexpr GLint kUnpackRowLength = 8;
  constexpr GLint kUnpackSkipPixels = 2;
  constexpr GLint kUnpackSkipRows = 1;

  GenHelper<cmds::GenTexturesImmediate>(kClientTextureId);
  DoBindTexture(GL_TEXTURE_2D, kClientTextureId);

  cmds::PixelStorei pixel_store_cmd;
  pixel_store_cmd.Init(GL_UNPACK_ROW_LENGTH, kUnpackRowLength);
  EXPECT_EQ(error::kNoError, ExecuteCmd(pixel_store_cmd));
  pixel_store_cmd.Init(GL_UNPACK_SKIP_PIXELS, kUnpackSkipPixels);
  EXPECT_EQ(error::kNoError, ExecuteCmd(pixel_store_cmd));
  pixel_store_cmd.Init(GL_UNPACK_SKIP_ROWS, kUnpackSkipRows);
  EXPECT_EQ(error::kNoError, ExecuteCmd(pixel_store_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());

  DoTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, kWidth, kHeight, 0, GL_RGBA,
               GL_UNSIGNED_BYTE, shared_memory_id_, kSharedMemoryOffset);
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  EXPECT_TRUE(tex_image_called_);
  EXPECT_EQ(0, tex_image_observed_row_length_);
  EXPECT_EQ(0, tex_image_observed_skip_pixels_);
  EXPECT_EQ(0, tex_image_observed_skip_rows_);
  EXPECT_EQ(kUnpackRowLength, unpack_row_length_);
  EXPECT_EQ(kUnpackSkipPixels, unpack_skip_pixels_);
  EXPECT_EQ(kUnpackSkipRows, unpack_skip_rows_);

  tex_image_called_ = false;
  tex_image_observed_row_length_ = -1;
  tex_image_observed_skip_pixels_ = -1;
  tex_image_observed_skip_rows_ = -1;

  cmds::TexSubImage2D sub_image_cmd;
  sub_image_cmd.Init(GL_TEXTURE_2D, 0, 0, 0, kWidth, kHeight, GL_RGBA,
                     GL_UNSIGNED_BYTE, shared_memory_id_, kSharedMemoryOffset,
                     GL_FALSE);
  EXPECT_EQ(error::kNoError, ExecuteCmd(sub_image_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  EXPECT_TRUE(tex_image_called_);
  EXPECT_EQ(0, tex_image_observed_row_length_);
  EXPECT_EQ(0, tex_image_observed_skip_pixels_);
  EXPECT_EQ(0, tex_image_observed_skip_rows_);
  EXPECT_EQ(kUnpackRowLength, unpack_row_length_);
  EXPECT_EQ(kUnpackSkipPixels, unpack_skip_pixels_);
  EXPECT_EQ(kUnpackSkipRows, unpack_skip_rows_);
}

TEST_F(GLES3DecoderPassthroughTest, ReadPixelsAsyncGenBuffersFailure) {
  auto* result = GetSharedMemoryAs<cmds::ReadPixels::Result*>();
  const GLsizei kWidth = 4;
  const GLsizei kHeight = 4;
  uint32_t result_shm_id = shared_memory_id_;
  uint32_t result_shm_offset = kSharedMemoryOffset;
  uint32_t pixels_shm_id = shared_memory_id_;
  uint32_t pixels_shm_offset = kSharedMemoryOffset + sizeof(*result);
  constexpr uint8_t kSentinel = 0xEE;
  // SAFETY: `kSharedMemoryOffset + sizeof(*result) + kWidth * kHeight * 4`
  // (128 + 16 + 64 = 208 bytes) fits well within `kSharedBufferSize` (2048).
  auto pixels_span =
      UNSAFE_BUFFERS(base::span(reinterpret_cast<uint8_t*>(result + 1),
                                static_cast<size_t>(kWidth * kHeight * 4)));
  std::ranges::fill(pixels_span, kSentinel);

  gl::glGenBuffersARBProc prev_gen_buffers_fn =
      gl::g_current_gl_driver->fn.glGenBuffersARBFn;
  gl::g_current_gl_driver->fn.glGenBuffersARBFn =
      &FailGenBuffersForAsyncReadPixels;
  base::ScopedClosureRunner restore_gen_buffers(base::BindOnce(
      [](gl::glGenBuffersARBProc prev) {
        gl::g_current_gl_driver->fn.glGenBuffersARBFn = prev;
      },
      prev_gen_buffers_fn));

  cmds::ReadPixels read_pixels_cmd;
  read_pixels_cmd.Init(0, 0, kWidth, kHeight, GL_RGBA, GL_UNSIGNED_BYTE,
                       pixels_shm_id, pixels_shm_offset, result_shm_id,
                       result_shm_offset, true);
  result->success = 0;

  EXPECT_EQ(error::kNoError, ExecuteCmd(read_pixels_cmd));
  // Read shared memory results before GetGLError(), which reuses shared memory.
  EXPECT_EQ(0u, result->success);
  EXPECT_TRUE(std::ranges::all_of(
      pixels_span, [](uint8_t value) { return value == kSentinel; }));
  EXPECT_EQ(GL_OUT_OF_MEMORY, GetGLError());
  EXPECT_FALSE(GetDecoder()->HasMoreIdleWork());
  EXPECT_TRUE(GetPendingReadPixels().empty());

  // Verify subsequent async ReadPixels succeeds once buffer generation works.
  restore_gen_buffers.RunAndReset();
  result->success = 0;
  EXPECT_EQ(error::kNoError, ExecuteCmd(read_pixels_cmd));
  EXPECT_EQ(GL_NO_ERROR, GetGLError());
  EXPECT_TRUE(GetDecoder()->HasMoreIdleWork());
  EXPECT_EQ(1u, GetPendingReadPixels().size());

  result->success = 0;
  cmds::Finish finish_cmd;
  finish_cmd.Init();
  EXPECT_EQ(error::kNoError, ExecuteCmd(finish_cmd));
  EXPECT_EQ(1u, result->success);
  EXPECT_TRUE(GetPendingReadPixels().empty());
}

}  // namespace gpu::gles2
