// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_WEBGPU_EXTERNAL_TEXTURE_HELPER_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_WEBGPU_EXTERNAL_TEXTURE_HELPER_H_

#include <array>

#include "base/memory/raw_ptr.h"
#include "base/types/expected.h"
#include "media/base/video_frame.h"
#include "third_party/angle/include/GLES2/gl2.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/modules/webgpu/dawn_object.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/graphics/predefined_color_space.h"

namespace gfx {
class ColorSpace;
}  // namespace gfx

namespace blink {

class ExceptionState;
class HTMLVideoElement;
class VideoFrame;
class WebGPUMailboxTexture;

struct ColorSpaceConversionConstants {
  std::array<float, 9> gamut_conversion_matrix;
  std::array<float, 7> src_transfer_constants;
  std::array<float, 7> dst_transfer_constants;
};

struct ExternalTextureSource {
  scoped_refptr<media::VideoFrame> media_video_frame = nullptr;
  std::optional<media::VideoFrame::ID> media_video_frame_unique_id =
      std::nullopt;
};

struct ExternalTexture {
  wgpu::ExternalTexture wgpu_external_texture = nullptr;
  scoped_refptr<WebGPUMailboxTexture> mailbox_texture = nullptr;
  bool is_zero_copy = false;
};

std::array<float, 12> GetYUVToRGBMatrix(gfx::ColorSpace color_space,
                                        size_t bit_depth);

ColorSpaceConversionConstants GetColorSpaceConversionConstants(
    gfx::ColorSpace src_color_space,
    gfx::ColorSpace dst_color_space);

bool IsSameGamutAndGamma(gfx::ColorSpace src_color_space,
                         gfx::ColorSpace dst_color_space);

// Errors returned when extracting an external image or video source.
enum class ExternalImageError {
  // The image bitmap has been detached or closed.
  kDetachedImageBitmap,

  // The image data buffer has been detached.
  kDetachedImageData,

  // The video source has no available frame.
  kMissingVideoFrame,

  // No video source was provided.
  kMissingVideoSource,

  // The canvas does not have a rendering context.
  kNoRenderingContext,

  // Could not allocate memory for the image data pixels.
  kOutOfMemory,

  // The canvas has transferred control to an offscreen canvas.
  kPlaceholderCanvas,

  // The source is tainted by cross-origin data.
  kTaintedOrigin,

  // The offscreen canvas has been transferred.
  kTransferredOffscreenCanvas,

  // An unexpected error prevented extracting usable pixel data from the source
  // (for example, an unloaded or undecodable image, or an empty or broken
  // canvas).
  kUnexpectedError,

  // The video frame has a zero width or height.
  kZeroSizedVideoFrame,
};

struct ExternalImageErrorMapping {
  DOMExceptionCode dom_exception;
  // GL_NO_ERROR when the error does not map to a GL error.
  GLenum gl_error;
  const char* message;
};

ExternalImageErrorMapping GetExternalImageErrorMapping(
    ExternalImageError error);

// Throws the WebGPU `DOMException` corresponding to `error`.
void ThrowExternalImageError(ExternalImageError error,
                             ExceptionState& exception_state);

base::expected<ExternalTextureSource, ExternalImageError>
GetExternalTextureSourceFromVideoElement(HTMLVideoElement* video);

base::expected<ExternalTextureSource, ExternalImageError>
GetExternalTextureSourceFromVideoFrame(VideoFrame* frame);

MODULES_EXPORT std::optional<ExternalTexture> CreateExternalTexture(
    GPUDevice* device,
    PredefinedColorSpace dst_predefined_color_space,
    scoped_refptr<media::VideoFrame> media_video_frame);
}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_WEBGPU_EXTERNAL_TEXTURE_HELPER_H_
