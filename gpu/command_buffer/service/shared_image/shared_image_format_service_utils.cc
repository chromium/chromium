// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/service/shared_image/shared_image_format_service_utils.h"

#include "base/check.h"
#include "base/check_op.h"
#include "base/logging.h"
#include "base/notreached.h"
#include "build/buildflag.h"
#include "components/viz/common/resources/shared_image_format_utils.h"
#include "gpu/command_buffer/service/feature_info.h"
#include "gpu/command_buffer/service/gles2_cmd_validation.h"
#include "gpu/vulkan/vulkan_ycbcr_info.h"
#include "ui/gfx/color_space.h"
#include "ui/gl/gl_bindings.h"
#include "ui/gl/gl_version_info.h"

#if BUILDFLAG(SKIA_USE_DAWN)
#include "third_party/skia/include/gpu/graphite/dawn/DawnTypes.h"
#endif

#if BUILDFLAG(SKIA_USE_GRAPHITE_VULKAN)
#include "gpu/command_buffer/service/skia_utils.h"
#include "third_party/skia/include/gpu/graphite/vk/VulkanGraphiteTypes.h"
#endif

namespace gpu {

using PlaneConfig = viz::SharedImageFormat::PlaneConfig;
using ChannelFormat = viz::SharedImageFormat::ChannelFormat;
using Subsampling = viz::SharedImageFormat::Subsampling;

namespace {

#if BUILDFLAG(ENABLE_VULKAN)
VkFormat ToVkFormatSinglePlanarInternal(viz::SharedImageFormat format) {
  CHECK(format.is_single_plane());
  if (format == viz::SinglePlaneFormat::kRGBA_8888) {
    return VK_FORMAT_R8G8B8A8_UNORM;  // or VK_FORMAT_R8G8B8A8_SRGB
  } else if (format == viz::SinglePlaneFormat::kRGBA_4444) {
    return VK_FORMAT_R4G4B4A4_UNORM_PACK16;
  } else if (format == viz::SinglePlaneFormat::kBGRA_8888) {
    return VK_FORMAT_B8G8R8A8_UNORM;
  } else if (format == viz::SinglePlaneFormat::kR_8) {
    return VK_FORMAT_R8_UNORM;
  } else if (format == viz::SinglePlaneFormat::kBGR_565) {
    return VK_FORMAT_R5G6B5_UNORM_PACK16;
  } else if (format == viz::SinglePlaneFormat::kRG_88) {
    return VK_FORMAT_R8G8_UNORM;
  } else if (format == viz::SinglePlaneFormat::kRGBA_F16) {
    return VK_FORMAT_R16G16B16A16_SFLOAT;
  } else if (format == viz::SinglePlaneFormat::kR_16) {
    return VK_FORMAT_R16_UNORM;
  } else if (format == viz::SinglePlaneFormat::kRG_1616) {
    return VK_FORMAT_R16G16_UNORM;
  } else if (format == viz::SinglePlaneFormat::kRGBX_8888) {
    return VK_FORMAT_R8G8B8A8_UNORM;
  } else if (format == viz::SinglePlaneFormat::kBGRX_8888) {
    return VK_FORMAT_B8G8R8A8_UNORM;
  } else if (format == viz::SinglePlaneFormat::kRGBA_1010102) {
    return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
  } else if (format == viz::SinglePlaneFormat::kBGRA_1010102) {
    return VK_FORMAT_A2R10G10B10_UNORM_PACK32;
  } else if (format == viz::SinglePlaneFormat::kETC1) {
    return VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK;
  } else if (format == viz::SinglePlaneFormat::kR_F16) {
    return VK_FORMAT_R16_SFLOAT;
  }
  return VK_FORMAT_UNDEFINED;
}
#endif

// Returns GL data format for given `format`.
GLenum GLDataFormat(viz::SharedImageFormat format, int plane_index) {
  DCHECK(format.IsValidPlaneIndex(plane_index));
  if (format.is_single_plane()) {
    if (format == viz::SinglePlaneFormat::kRGBA_8888 ||
        format == viz::SinglePlaneFormat::kRGBA_4444 ||
        format == viz::SinglePlaneFormat::kRGBA_F16 ||
        format == viz::SinglePlaneFormat::kRGBA_1010102 ||
        format == viz::SinglePlaneFormat::kBGRA_1010102 ||
        // Y410 is sampled through the aliased R10G10B10A2 format.
        format == viz::SinglePlaneFormat::kY410 ||
        // Y210 is sampled through the aliased R16G16B16A16 format.
        format == viz::SinglePlaneFormat::kY210) {
      return GL_RGBA;
    } else if (format == viz::SinglePlaneFormat::kBGRA_8888) {
      return GL_BGRA_EXT;
    } else if (format == viz::SinglePlaneFormat::kBGR_565 ||
               format == viz::SinglePlaneFormat::kETC1 ||
               format == viz::SinglePlaneFormat::kRGBX_8888 ||
               format == viz::SinglePlaneFormat::kBGRX_8888) {
      return GL_RGB;
    } else if (format == viz::SinglePlaneFormat::kR_8 ||
               format == viz::SinglePlaneFormat::kR_16 ||
               format == viz::SinglePlaneFormat::kR_F16) {
      return GL_RED_EXT;
    } else if (format == viz::SinglePlaneFormat::kRG_88 ||
               format == viz::SinglePlaneFormat::kRG_1616) {
      return GL_RG_EXT;
    }

    return GL_ZERO;
  }

  // For multiplanar formats without external sampler, GL formats are per
  // plane. For single channel planes Y, U, V, A return GL_RED_EXT. For 2
  // channel plane UV return GL_RG_EXT.
  int num_channels = format.NumChannelsInPlane(plane_index);
  DCHECK_LE(num_channels, 2);
  return num_channels == 2 ? GL_RG_EXT : GL_RED_EXT;
}

// Returns GL data type for given `format`.
GLenum GLDataType(viz::SharedImageFormat format) {
  if (format.is_single_plane()) {
    if (format == viz::SinglePlaneFormat::kRGBA_8888 ||
        format == viz::SinglePlaneFormat::kBGRA_8888 ||
        format == viz::SinglePlaneFormat::kETC1 ||
        format == viz::SinglePlaneFormat::kR_8 ||
        format == viz::SinglePlaneFormat::kRG_88 ||
        format == viz::SinglePlaneFormat::kRGBX_8888 ||
        format == viz::SinglePlaneFormat::kBGRX_8888) {
      return GL_UNSIGNED_BYTE;
    } else if (format == viz::SinglePlaneFormat::kRGBA_4444) {
      return GL_UNSIGNED_SHORT_4_4_4_4;
    } else if (format == viz::SinglePlaneFormat::kBGR_565) {
      return GL_UNSIGNED_SHORT_5_6_5;
    } else if (format == viz::SinglePlaneFormat::kR_F16 ||
               format == viz::SinglePlaneFormat::kRGBA_F16) {
      return GL_HALF_FLOAT_OES;
    } else if (format == viz::SinglePlaneFormat::kR_16 ||
               format == viz::SinglePlaneFormat::kRG_1616 ||
               format == viz::SinglePlaneFormat::kY210) {
      return GL_UNSIGNED_SHORT;
    } else if (format == viz::SinglePlaneFormat::kRGBA_1010102 ||
               format == viz::SinglePlaneFormat::kBGRA_1010102 ||
               format == viz::SinglePlaneFormat::kY410) {
      return GL_UNSIGNED_INT_2_10_10_10_REV_EXT;
    }

    return GL_ZERO;
  }

  switch (format.channel_format()) {
    case ChannelFormat::k8:
      return GL_UNSIGNED_BYTE;
    case ChannelFormat::k10:
      return GL_UNSIGNED_SHORT;
    case ChannelFormat::k16:
      return GL_UNSIGNED_SHORT;
    case ChannelFormat::k16F:
      return GL_HALF_FLOAT_OES;
  }
}

// Returns the GL format used internally for matching with the texture format
// for a given `format`.
GLenum GLInternalFormat(viz::SharedImageFormat format, int plane_index) {
  DCHECK(format.IsValidPlaneIndex(plane_index));
  if (format.is_single_plane()) {
    // In GLES2, the internal format must match the texture format. (It no
    // longer is true in GLES3, however it still holds for the BGRA
    // extension.) GL_EXT_texture_norm16 follows GLES3 semantics and only
    // exposes a sized internal format (GL_R16_EXT).
    if (format == viz::SinglePlaneFormat::kR_16) {
      return GL_R16_EXT;
    } else if (format == viz::SinglePlaneFormat::kRG_1616) {
      return GL_RG16_EXT;
    } else if (format == viz::SinglePlaneFormat::kETC1) {
      return GL_ETC1_RGB8_OES;
    } else if (format == viz::SinglePlaneFormat::kRGBA_1010102 ||
               format == viz::SinglePlaneFormat::kBGRA_1010102 ||
               // Y410 is sampled through the aliased R10G10B10A2 format.
               format == viz::SinglePlaneFormat::kY410) {
      return GL_RGB10_A2_EXT;
    } else if (format == viz::SinglePlaneFormat::kY210) {
      // Y210 is sampled through the aliased R16G16B16A16 format (each texel
      // holds two pixels), exposed by ANGLE at half width.
      return GL_RGBA16_EXT;
    }
    return GLDataFormat(format, /*plane_index=*/0);
  }

  // For multiplanar formats without external sampler, GL formats are per
  // plane. For single channel 8-bit planes Y, U, V, A return GL_RED_EXT. For
  // single channel 10/16-bit planes Y,  U, V, A return GL_R16_EXT. For 2
  // channel plane 8-bit UV return GL_RG_EXT. For 2 channel plane 10/16-bit UV
  // return GL_RG16_EXT.
  int num_channels = format.NumChannelsInPlane(plane_index);
  DCHECK_LE(num_channels, 2);
  switch (format.channel_format()) {
    case ChannelFormat::k8:
      return num_channels == 2 ? GL_RG_EXT : GL_RED_EXT;
    case ChannelFormat::k10:
    case ChannelFormat::k16:
      return num_channels == 2 ? GL_RG16_EXT : GL_R16_EXT;
    case ChannelFormat::k16F:
      return num_channels == 2 ? GL_RG16F_EXT : GL_R16F_EXT;
  }
}

// Returns texture storage format for given `format`.
GLenum TextureStorageFormat(viz::SharedImageFormat format,
                            int plane_index,
                            bool use_angle_rgbx_format) {
  DCHECK(format.IsValidPlaneIndex(plane_index));
  if (format.is_single_plane()) {
    if (format == viz::SinglePlaneFormat::kRGBA_8888) {
      return GL_RGBA8_OES;
    } else if (format == viz::SinglePlaneFormat::kBGRA_8888) {
      return GL_BGRA8_EXT;
    } else if (format == viz::SinglePlaneFormat::kRGBA_F16) {
      return GL_RGBA16F_EXT;
    } else if (format == viz::SinglePlaneFormat::kRGBA_4444) {
      return GL_RGBA4;
    } else if (format == viz::SinglePlaneFormat::kBGR_565) {
      return GL_RGB565;
    } else if (format == viz::SinglePlaneFormat::kR_8) {
      return GL_R8_EXT;
    } else if (format == viz::SinglePlaneFormat::kRG_88) {
      return GL_RG8_EXT;
    } else if (format == viz::SinglePlaneFormat::kR_F16) {
      return GL_R16F_EXT;
    } else if (format == viz::SinglePlaneFormat::kR_16) {
      return GL_R16_EXT;
    } else if (format == viz::SinglePlaneFormat::kRG_1616) {
      return GL_RG16_EXT;
    } else if (format == viz::SinglePlaneFormat::kRGBX_8888 ||
               format == viz::SinglePlaneFormat::kBGRX_8888) {
      return use_angle_rgbx_format ? GL_RGBX8_ANGLE : GL_RGB8_OES;
    } else if (format == viz::SinglePlaneFormat::kETC1) {
      return GL_ETC1_RGB8_OES;
    } else if (format == viz::SinglePlaneFormat::kRGBA_1010102 ||
               format == viz::SinglePlaneFormat::kBGRA_1010102 ||
               // Y410 is sampled through the aliased R10G10B10A2 format.
               format == viz::SinglePlaneFormat::kY410) {
      return GL_RGB10_A2_EXT;
    } else if (format == viz::SinglePlaneFormat::kY210) {
      // Y210 is sampled through the aliased R16G16B16A16 format (each texel
      // holds two pixels), exposed by ANGLE at half width.
      return GL_RGBA16_EXT;
    }

    NOTREACHED();
  }

  // For multiplanar formats without external sampler, GL formats are per
  // plane. For single channel 8-bit planes Y, U, V, A return GL_R8_EXT. For
  // single channel 10/16-bit planes Y,  U, V, A return GL_R16_EXT. For 2
  // channel plane 8-bit UV return GL_RG8_EXT. For 2 channel plane 10/16-bit
  // UV return GL_RG16_EXT.
  int num_channels = format.NumChannelsInPlane(plane_index);
  DCHECK_LE(num_channels, 2);
  switch (format.channel_format()) {
    case ChannelFormat::k8:
      return num_channels == 2 ? GL_RG8_EXT : GL_R8_EXT;
    case ChannelFormat::k10:
    case ChannelFormat::k16:
      return num_channels == 2 ? GL_RG16_EXT : GL_R16_EXT;
    case ChannelFormat::k16F:
      return num_channels == 2 ? GL_RG16F_EXT : GL_R16F_EXT;
  }
}
}  // namespace

bool IsSizeForBufferHandleValid(const gfx::Size& size,
                                viz::SharedImageFormat format) {
  if (format.is_single_plane()) {
    return true;
  }

#if BUILDFLAG(IS_CHROMEOS)
  // Allow odd size for CrOS.
  // TODO(https://crbug.com/1208788, https://crbug.com/1224781): Merge this
  // with the path that uses viz::IsOddSizeMultiPlanarBuffersAllowed.
  return true;
#else
  auto [width_scale, height_scale] = format.GetSubsamplingScale();
  if (size.width() % width_scale &&
      !viz::IsOddSizeMultiPlanarBuffersAllowed()) {
    return false;
  }
  if (size.height() % height_scale &&
      !viz::IsOddSizeMultiPlanarBuffersAllowed()) {
    return false;
  }
  return true;
#endif  // BUILDFLAG(IS_CHROMEOS)
}

viz::SharedImageFormat GetEffectiveCopyFormat(viz::SharedImageFormat format) {
  if (!format.PrefersExternalSampler()) {
    return format;
  }
  switch (format.channel_format()) {
    case viz::SharedImageFormat::ChannelFormat::k8:
      return viz::SinglePlaneFormat::kRGBA_8888;
    case viz::SharedImageFormat::ChannelFormat::k10:
      return viz::SinglePlaneFormat::kRGBA_1010102;
    case viz::SharedImageFormat::ChannelFormat::k16:
    case viz::SharedImageFormat::ChannelFormat::k16F:
      return viz::SinglePlaneFormat::kRGBA_F16;
  }
}

SkYUVAInfo::PlaneConfig ToSkYUVAPlaneConfig(viz::SharedImageFormat format) {
  if (format.IsPackedYUV()) {
    if (format == viz::SinglePlaneFormat::kY410) {
      // Y410's 32-bit word layout is U:Y:V:A in bits 0-9:10-19:20-29:30-31,
      // i.e. U, Y, V, A in the R, G, B, A channels. The format is opaque and
      // the 2 bit alpha is not reliably set, so it is left out.
      return SkYUVAInfo::PlaneConfig::kUYV;
    }
    CHECK(format == viz::SinglePlaneFormat::kY210);
    // Y210 packs two pixels into one RGBA16 texel as Y0-U-Y1-V (Y in R/B, U in
    // G, V in A) at half width; sampled through the aliased R16G16B16A16 view.
    return SkYUVAInfo::PlaneConfig::kYUYV;
  }
  switch (format.plane_config()) {
    case PlaneConfig::kY_U_V:
      return SkYUVAInfo::PlaneConfig::kY_U_V;
    case PlaneConfig::kY_V_U:
      return SkYUVAInfo::PlaneConfig::kY_V_U;
    case PlaneConfig::kY_UV:
      return SkYUVAInfo::PlaneConfig::kY_UV;
    case PlaneConfig::kY_UV_A:
      return SkYUVAInfo::PlaneConfig::kY_UV_A;
    case PlaneConfig::kY_U_V_A:
      return SkYUVAInfo::PlaneConfig::kY_U_V_A;
  }
}

SkYUVAInfo::Subsampling ToSkYUVASubsampling(viz::SharedImageFormat format) {
  if (format.IsPackedYUV()) {
    if (format == viz::SinglePlaneFormat::kY410) {
      return SkYUVAInfo::Subsampling::k444;
    }
    CHECK(format == viz::SinglePlaneFormat::kY210);
    return SkYUVAInfo::Subsampling::k422;
  }
  switch (format.subsampling()) {
    case Subsampling::k420:
      return SkYUVAInfo::Subsampling::k420;
    case Subsampling::k422:
      return SkYUVAInfo::Subsampling::k422;
    case Subsampling::k444:
      return SkYUVAInfo::Subsampling::k444;
  }
}

SkColorType ToClosestSkColorTypeExternalSampler(viz::SharedImageFormat format) {
  CHECK(format.PrefersExternalSampler());
  auto channel_format = format.channel_format();
  switch (channel_format) {
    case ChannelFormat::k8:
      return format.HasAlpha() ? kRGBA_8888_SkColorType : kRGB_888x_SkColorType;
    case ChannelFormat::k10:
      return kRGBA_1010102_SkColorType;
    case ChannelFormat::k16:
      return kR16G16B16A16_unorm_SkColorType;
    case ChannelFormat::k16F:
      return kRGBA_F16_SkColorType;
  }
}

GLFormatCaps::GLFormatCaps() = default;

GLFormatCaps::GLFormatCaps(const gles2::FeatureInfo* feature_info)
    : angle_rgbx_internal_format_(
          feature_info->feature_flags().angle_rgbx_internal_format),
      oes_texture_float_available_(feature_info->oes_texture_float_available()),
      ext_texture_rg_(feature_info->feature_flags().ext_texture_rg),
      ext_texture_norm16_(feature_info->feature_flags().ext_texture_norm16),
      enable_texture_half_float_linear_(
          feature_info->feature_flags().enable_texture_half_float_linear),
      is_atleast_gles3_(feature_info->gl_version_info().IsAtLeastGLES(3, 0)),
      valid_pixel_types_(feature_info->validators()->pixel_type.GetValues()),
      valid_texture_internal_formats_(
          feature_info->validators()->texture_internal_format.GetValues()),
      valid_texture_storage_internal_formats_(
          feature_info->validators()
              ->texture_internal_format_storage.GetValues()),
      valid_texture_formats_(
          feature_info->validators()->texture_format.GetValues()),
      valid_compressed_texture_formats_(
          feature_info->validators()->compressed_texture_format.GetValues()) {}

GLFormatCaps::GLFormatCaps(const GLFormatCaps&) = default;
GLFormatCaps& GLFormatCaps::operator=(const GLFormatCaps&) = default;
GLFormatCaps::GLFormatCaps(GLFormatCaps&&) = default;
GLFormatCaps& GLFormatCaps::operator=(GLFormatCaps&&) = default;
GLFormatCaps::~GLFormatCaps() = default;

GLFormatDesc GLFormatCaps::ToGLFormatDescExternalSampler(
    viz::SharedImageFormat format) const {
  CHECK(format.PrefersExternalSampler());
  GLenum ext_format = format.HasAlpha() ? GL_RGBA : GL_RGB;
  GLFormatDesc gl_format;
  gl_format.data_type = GL_NONE;
  gl_format.data_format = ext_format;
  gl_format.image_internal_format = ext_format;
  switch (format.channel_format()) {
    case ChannelFormat::k8:
      gl_format.storage_internal_format =
          format.HasAlpha() ? GL_RGBA8_OES : GL_RGB8_OES;
      break;
    case ChannelFormat::k10:
      gl_format.storage_internal_format = GL_RGB10_A2_EXT;
      break;
    case ChannelFormat::k16:
      gl_format.storage_internal_format = GL_RGBA16_EXT;
      break;
    case ChannelFormat::k16F:
      gl_format.storage_internal_format = GL_RGBA16F_EXT;
      break;
  }
  gl_format.target = GL_TEXTURE_EXTERNAL_OES;
  return gl_format;
}

GLFormatDesc GLFormatCaps::ToGLFormatDesc(viz::SharedImageFormat format,
                                          int plane_index) const {
  GLFormatDesc gl_format;
  gl_format.data_type = GLDataType(format);
  gl_format.data_format = GLDataFormat(format, plane_index);
  gl_format.image_internal_format = GLInternalFormat(format, plane_index);
  gl_format.storage_internal_format =
      TextureStorageFormat(format, plane_index, angle_rgbx_internal_format_);
  if (format.is_multi_plane()) {
    gl_format.data_format =
        GetFallbackFormatIfNotSupported(gl_format.data_format);
    gl_format.image_internal_format =
        GetFallbackFormatIfNotSupported(gl_format.image_internal_format);
    gl_format.storage_internal_format =
        GetFallbackFormatIfNotSupported(gl_format.storage_internal_format);
  }
  gl_format.target = GL_TEXTURE_2D;
  return gl_format;
}

GLFormatDesc GLFormatCaps::ToGLFormatDescOverrideHalfFloatType(
    viz::SharedImageFormat format,
    int plane_index) const {
  GLFormatDesc format_desc = ToGLFormatDesc(format, plane_index);
  // GL_HALF_FLOAT and GL_HALF_FLOAT_OES have different values so cannot be used
  // interchangeably.
  if (format_desc.data_type == GL_HALF_FLOAT_OES &&
      !oes_texture_float_available_) {
    format_desc.data_type = GL_HALF_FLOAT;
  }
  // ES3 requires using sized internal format for GL_HALF_FLOAT.
  if (format_desc.image_internal_format == GL_RGBA &&
      format_desc.data_format == GL_RGBA &&
      format_desc.data_type == GL_HALF_FLOAT) {
    format_desc.image_internal_format = GL_RGBA16F;
  }
  if (format_desc.image_internal_format == GL_RED_EXT &&
      format_desc.data_format == GL_RED_EXT &&
      format_desc.data_type == GL_HALF_FLOAT) {
    format_desc.image_internal_format = GL_R16F;
  }
  return format_desc;
}

GLenum GLFormatCaps::GetFallbackFormatIfNotSupported(GLenum gl_format) const {
  // No fallback for sized/unsize R8, RG8 format without texture_rg extension.
  if ((gl_format == GL_RED_EXT || gl_format == GL_R8_EXT ||
       gl_format == GL_RG_EXT || gl_format == GL_RG8_EXT) &&
      !ext_texture_rg_) {
    return GL_ZERO;
  }
  // No fallback for R16, RG16 format without texture_norm16 extension.
  if ((gl_format == GL_R16_EXT || gl_format == GL_RG16_EXT) &&
      !ext_texture_norm16_) {
    return GL_ZERO;
  }
  // No fallback for R16F format based on extensions and ES3 support.
  if (gl_format == GL_R16F_EXT &&
      (!is_atleast_gles3_ && !enable_texture_half_float_linear_)) {
    return GL_ZERO;
  }
  // No fallback for RG16F format without texture_rg extension.
  if (gl_format == GL_RG16F_EXT && !ext_texture_rg_) {
    return GL_ZERO;
  }
  // Return original format if its supported.
  return gl_format;
}

#if BUILDFLAG(ENABLE_VULKAN)
bool HasVkFormat(viz::SharedImageFormat format) {
  if (format.is_single_plane()) {
    return ToVkFormatSinglePlanarInternal(format) != VK_FORMAT_UNDEFINED;
  }
  if (format.PrefersExternalSampler()) {
    return ToVkFormatExternalSampler(format) != VK_FORMAT_UNDEFINED;
  }
  for (int plane = 0; plane < format.NumberOfPlanes(); plane++) {
    if (ToVkFormat(format, plane) == VK_FORMAT_UNDEFINED) {
      return false;
    }
  }
  return true;
}

VkFormat ToVkFormatExternalSampler(viz::SharedImageFormat format) {
  CHECK(format.PrefersExternalSampler());

  // Return early for unsupported kY_UV_A plane configs.
  if (format.plane_config() == PlaneConfig::kY_UV_A) {
    return VK_FORMAT_UNDEFINED;
  }

  switch (format.channel_format()) {
    case ChannelFormat::k8:
      return format.plane_config() == PlaneConfig::kY_UV
                 ? VK_FORMAT_G8_B8R8_2PLANE_420_UNORM
                 : VK_FORMAT_G8_B8_R8_3PLANE_420_UNORM;
    case ChannelFormat::k10:
      return format.plane_config() == PlaneConfig::kY_UV
                 ? VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16
                 : VK_FORMAT_G10X6_B10X6_R10X6_3PLANE_420_UNORM_3PACK16;
    case ChannelFormat::k16:
      return format.plane_config() == PlaneConfig::kY_UV
                 ? VK_FORMAT_G16_B16R16_2PLANE_420_UNORM
                 : VK_FORMAT_G16_B16_R16_3PLANE_420_UNORM;
    case ChannelFormat::k16F:
      return VK_FORMAT_UNDEFINED;
  }
}

VkFormat ToVkFormatSinglePlanar(viz::SharedImageFormat format) {
  CHECK(format.is_single_plane());
  auto result = ToVkFormatSinglePlanarInternal(format);
  DCHECK_NE(result, VK_FORMAT_UNDEFINED)
      << "Unsupported format " << format.ToString();
  return result;
}

VkFormat ToVkFormat(viz::SharedImageFormat format, int plane_index) {
  DCHECK(format.IsValidPlaneIndex(plane_index));

  if (format.is_single_plane()) {
    return ToVkFormatSinglePlanar(format);
  }

  // Since the format has PrefersExternalSampler() false we create a separate
  // VkImage per plane and return the single planar equivalents. NOTE: Callsites
  // that handle formats with external sampling need to call
  // ToVkFormatExternalSampler() if external sampling is being used.
  CHECK(!format.PrefersExternalSampler());
  int num_channels = format.NumChannelsInPlane(plane_index);
  CHECK_LE(num_channels, 2);
  switch (format.channel_format()) {
    case ChannelFormat::k8:
      return num_channels == 2 ? VK_FORMAT_R8G8_UNORM : VK_FORMAT_R8_UNORM;
    case ChannelFormat::k10:
    case ChannelFormat::k16:
      return num_channels == 2 ? VK_FORMAT_R16G16_UNORM : VK_FORMAT_R16_UNORM;
    case ChannelFormat::k16F:
      return num_channels == 2 ? VK_FORMAT_R16G16_SFLOAT : VK_FORMAT_R16_SFLOAT;
  }
}

VkImageUsageFlags SupportedVkImageUsage(viz::SharedImageFormat format,
                                        bool is_yuv_plane) {
  // TextureBinding usage is always supported.
  VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT;

  if (format.PrefersExternalSampler()) {
    return usage;
  }

  if (format == viz::SinglePlaneFormat::kETC1) {
    return usage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
           VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  }

  if (!is_yuv_plane) {
    return usage | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
           VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT |
           VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  }

  return usage;
}
#endif

#if BUILDFLAG(IS_WIN)
// Formats supported with no GpuMemoryBufferHandle.
DXGI_FORMAT ToDXGIFormat(viz::SharedImageFormat format) {
  if (format == viz::SinglePlaneFormat::kRGBA_F16) {
    return DXGI_FORMAT_R16G16B16A16_FLOAT;
  } else if (format == viz::SinglePlaneFormat::kBGRA_8888 ||
             format == viz::SinglePlaneFormat::kBGRX_8888) {
    return DXGI_FORMAT_B8G8R8A8_UNORM;
  } else if (format == viz::SinglePlaneFormat::kRGBA_8888 ||
             format == viz::SinglePlaneFormat::kRGBX_8888) {
    return DXGI_FORMAT_R8G8B8A8_UNORM;
  } else if (format == viz::MultiPlaneFormat::kNV12) {
    return DXGI_FORMAT_NV12;
  } else if (format == viz::MultiPlaneFormat::kP010) {
    return DXGI_FORMAT_P010;
  } else if (format == viz::SinglePlaneFormat::kRGBA_1010102) {
    return DXGI_FORMAT_R10G10B10A2_UNORM;
  } else if (format == viz::SinglePlaneFormat::kY410) {
    return DXGI_FORMAT_Y410;
  } else if (format == viz::SinglePlaneFormat::kY210) {
    return DXGI_FORMAT_Y210;
  } else if (format == viz::SinglePlaneFormat::kR_8) {
    // TOOD(crbug.com/416285370): Remove these single channel format checks.
    return DXGI_FORMAT_R8_UNORM;
  } else if (format == viz::SinglePlaneFormat::kRG_88) {
    return DXGI_FORMAT_R8G8_UNORM;
  } else if (format == viz::SinglePlaneFormat::kR_16) {
    return DXGI_FORMAT_R16_UNORM;
  } else if (format == viz::SinglePlaneFormat::kRG_1616) {
    return DXGI_FORMAT_R16G16_UNORM;
  }
  return DXGI_FORMAT_UNKNOWN;
}
#endif  // BUILDFLAG(IS_WIN)

bool IsFormatSupportedForDawnGL(viz::SharedImageFormat format) {
  // Only single-plane formats whose GL texture storage format (from
  // GLFormatCaps) matches what Dawn expects for ToDawnFormat(format) are
  // supported:
  // - kRGBX_8888 / kBGRX_8888 allocate 3-channel GL_RGB8 / GL_RGBX8_ANGLE
  //   storage, whereas ToDawnFormat() maps them to 4-channel RGBA8Unorm /
  //   BGRA8Unorm, causing GL_INVALID_OPERATION on glTexSubImage2D.
  // - Formats without a ToDawnFormat() mapping (e.g. kRGBA_4444, kBGR_565,
  //   kBGRA_1010102) have no equivalent Dawn texture format.
  // - kETC1 maps to ETC2RGB8Unorm which does not match GL_ETC1_RGB8_OES.
  // - Multi-planar formats are not yet implemented for Dawn GL representations
  //   (see crbug.com/40278761).
  return format == viz::SinglePlaneFormat::kRGBA_8888 ||
         format == viz::SinglePlaneFormat::kBGRA_8888 ||
         format == viz::SinglePlaneFormat::kRGBA_F16 ||
         format == viz::SinglePlaneFormat::kR_8 ||
         format == viz::SinglePlaneFormat::kRG_88 ||
         format == viz::SinglePlaneFormat::kR_16 ||
         format == viz::SinglePlaneFormat::kRG_1616 ||
         format == viz::SinglePlaneFormat::kR_F16 ||
         format == viz::SinglePlaneFormat::kRGBA_1010102;
}

wgpu::TextureFormat ToDawnFormat(viz::SharedImageFormat format) {
  if (format == viz::SinglePlaneFormat::kRGBA_8888 ||
      format == viz::SinglePlaneFormat::kRGBX_8888) {
    return wgpu::TextureFormat::RGBA8Unorm;
  } else if (format == viz::SinglePlaneFormat::kBGRA_8888 ||
             format == viz::SinglePlaneFormat::kBGRX_8888) {
    return wgpu::TextureFormat::BGRA8Unorm;
  } else if (format == viz::SinglePlaneFormat::kR_8) {
    return wgpu::TextureFormat::R8Unorm;
  } else if (format == viz::SinglePlaneFormat::kRG_88) {
    return wgpu::TextureFormat::RG8Unorm;
  } else if (format == viz::SinglePlaneFormat::kR_16) {
    return wgpu::TextureFormat::R16Unorm;
  } else if (format == viz::SinglePlaneFormat::kR_F16) {
    return wgpu::TextureFormat::R16Float;
  } else if (format == viz::SinglePlaneFormat::kRG_1616) {
    return wgpu::TextureFormat::RG16Unorm;
  } else if (format == viz::SinglePlaneFormat::kRGBA_F16) {
    return wgpu::TextureFormat::RGBA16Float;
  } else if (format == viz::SinglePlaneFormat::kRGBA_1010102) {
    return wgpu::TextureFormat::RGB10A2Unorm;
  } else if (format == viz::SinglePlaneFormat::kETC1) {
    return wgpu::TextureFormat::ETC2RGB8Unorm;
  } else if (format == viz::MultiPlaneFormat::kNV12) {
    return wgpu::TextureFormat::R8BG8Biplanar420Unorm;
  } else if (format == viz::MultiPlaneFormat::kNV16) {
    return wgpu::TextureFormat::R8BG8Biplanar422Unorm;
  } else if (format == viz::MultiPlaneFormat::kNV24) {
    return wgpu::TextureFormat::R8BG8Biplanar444Unorm;
  } else if (format == viz::MultiPlaneFormat::kNV12A) {
    return wgpu::TextureFormat::R8BG8A8Triplanar420Unorm;
  } else if (format == viz::MultiPlaneFormat::kP010) {
    return wgpu::TextureFormat::R10X6BG10X6Biplanar420Unorm;
  } else if (format == viz::MultiPlaneFormat::kP210) {
    return wgpu::TextureFormat::R10X6BG10X6Biplanar422Unorm;
  } else if (format == viz::MultiPlaneFormat::kP410) {
    return wgpu::TextureFormat::R10X6BG10X6Biplanar444Unorm;
  }

  NOTREACHED() << "Unsupported format: " << format.ToString();
}

wgpu::TextureFormat ToDawnTextureViewFormat(viz::SharedImageFormat format,
                                            int plane_index) {
  // The multi plane formats create a separate image per plane and return the
  // single planar equivalents.
  if (format.is_multi_plane()) {
    int num_channels = format.NumChannelsInPlane(plane_index);
    switch (format.channel_format()) {
      case viz::SharedImageFormat::ChannelFormat::k8:
        return num_channels == 1 ? wgpu::TextureFormat::R8Unorm
                                 : wgpu::TextureFormat::RG8Unorm;
      case viz::SharedImageFormat::ChannelFormat::k10:
      case viz::SharedImageFormat::ChannelFormat::k16:
        return num_channels == 1 ? wgpu::TextureFormat::R16Unorm
                                 : wgpu::TextureFormat::RG16Unorm;
      case viz::SharedImageFormat::ChannelFormat::k16F:
        // `k16F` channel formats do not support UV planes.
        CHECK_EQ(num_channels, 1);
        return wgpu::TextureFormat::R16Float;
    }
  } else {
    // Fallback to return single-plane format.
    return ToDawnFormat(format);
  }
}

wgpu::TextureUsage SupportedDawnTextureUsage(
    viz::SharedImageFormat format,
    bool is_yuv_plane,
    bool is_dcomp_surface,
    bool supports_multiplanar_rendering,
    bool supports_multiplanar_copy) {
  // TextureBinding usage is always supported.
  wgpu::TextureUsage usage = wgpu::TextureUsage::TextureBinding;

  if (format.PrefersExternalSampler()) {
    return usage;
  }

  if (format == viz::SinglePlaneFormat::kETC1) {
    return usage | wgpu::TextureUsage::CopySrc | wgpu::TextureUsage::CopyDst;
  }

  if (is_dcomp_surface) {
    // Textures from DComp surfaces cannot be used as TextureBinding, however
    // DCompSurfaceImageBacking creates a textureable intermediate texture.
    // TODO(crbug.com/40277263): Remove TextureBinding usage when the
    // intermediate workaround is remove.
    return usage | wgpu::TextureUsage::RenderAttachment |
           wgpu::TextureUsage::CopySrc | wgpu::TextureUsage::CopyDst;
  }

  if (!is_yuv_plane) {
    return usage | wgpu::TextureUsage::RenderAttachment |
           wgpu::TextureUsage::CopySrc | wgpu::TextureUsage::CopyDst;
  }

  // This indirectly checks for MultiPlanarRenderTargets feature being supported
  // by the dawn backend device.
  if (supports_multiplanar_rendering) {
    usage |= wgpu::TextureUsage::RenderAttachment;
  }

  // This indirectly checks for MultiPlanarFormatExtendedUsages feature being
  // supported by the dawn backend device.
  if (supports_multiplanar_copy) {
    usage |= wgpu::TextureUsage::CopySrc | wgpu::TextureUsage::CopyDst;
  }

  return usage;
}

wgpu::TextureAspect ToDawnTextureAspect(bool is_yuv_plane, int plane_index) {
  if (!is_yuv_plane) {
    return wgpu::TextureAspect::All;
  }

  if (plane_index == 0) {
    return wgpu::TextureAspect::Plane0Only;
  } else if (plane_index == 1) {
    return wgpu::TextureAspect::Plane1Only;
  } else {
    DCHECK_EQ(plane_index, 2);
    return wgpu::TextureAspect::Plane2Only;
  }
}

wgpu::TextureAspect ToDawnTextureAspect(wgpu::TextureFormat wgpu_format,
                                        int plane_index) {
  bool is_yuv_plane =
      (wgpu_format == wgpu::TextureFormat::R8BG8Biplanar420Unorm ||
       wgpu_format == wgpu::TextureFormat::R8BG8Biplanar422Unorm ||
       wgpu_format == wgpu::TextureFormat::R8BG8Biplanar444Unorm ||
       wgpu_format == wgpu::TextureFormat::R10X6BG10X6Biplanar420Unorm ||
       wgpu_format == wgpu::TextureFormat::R10X6BG10X6Biplanar422Unorm ||
       wgpu_format == wgpu::TextureFormat::R10X6BG10X6Biplanar444Unorm ||
       wgpu_format == wgpu::TextureFormat::R8BG8A8Triplanar420Unorm);
  return ToDawnTextureAspect(is_yuv_plane, plane_index);
}

namespace {

#if BUILDFLAG(SKIA_USE_GRAPHITE_VULKAN)
skgpu::graphite::VulkanTextureInfo GraphiteVulkanTextureInfo(
    viz::SharedImageFormat format,
    int plane_index) {
  VkImageCreateFlags create_flags = 0;
  VkImageUsageFlags usage_flags =
      SupportedVkImageUsage(format, /*is_yuv_plane=*/false);
  VkFormat vk_format = format.PrefersExternalSampler()
                           ? ToVkFormatExternalSampler(format)
                           : ToVkFormat(format, plane_index);

  skgpu::graphite::VulkanTextureInfo image_info(
      VK_SAMPLE_COUNT_1_BIT, skgpu::Mipmapped::kNo, create_flags, vk_format,
      VK_IMAGE_TILING_OPTIMAL, usage_flags, VK_SHARING_MODE_EXCLUSIVE,
      VK_IMAGE_ASPECT_COLOR_BIT, skgpu::VulkanYcbcrConversionInfo());

  return image_info;
}
#endif

}  // namespace

skgpu::graphite::TextureInfo GraphiteBackendTextureInfo(
    GrContextType gr_context_type,
    viz::SharedImageFormat format,
    int plane_index,
    bool scanout_dcomp_surface) {
#if BUILDFLAG(SKIA_USE_DAWN)
  if (gr_context_type == GrContextType::kGraphiteDawn) {
    return skgpu::graphite::TextureInfos::MakeDawn(DawnBackendTextureInfo(
        format, /*readonly=*/false, /*is_yuv_plane=*/false, plane_index,
        /*array_slice=*/0, scanout_dcomp_surface,
        /*supports_multiplanar_rendering=*/false,
        /*support_multiplanar_copy=*/false));
  }
#endif
#if BUILDFLAG(SKIA_USE_GRAPHITE_VULKAN)
  if (gr_context_type == GrContextType::kGraphiteVulkan) {
    return skgpu::graphite::TextureInfos::MakeVulkan(
        GraphiteVulkanTextureInfo(format, plane_index));
  }
#endif
  NOTREACHED();
}

namespace {

#if BUILDFLAG(SKIA_USE_DAWN)
skgpu::graphite::DawnTextureInfo GraphiteDawnPromiseTextureInfo(
    viz::SharedImageFormat format,
    std::optional<VulkanYCbCrInfo> ycbcr_info,
    int plane_index) {
  skgpu::graphite::DawnTextureInfo dawn_texture_info;
  dawn_texture_info.fSampleCount = skgpu::graphite::SampleCount::k1;

  if (ycbcr_info || format.PrefersExternalSampler()) {
    dawn_texture_info.fFormat = wgpu::TextureFormat::OpaqueYCbCrAndroid;
    dawn_texture_info.fViewFormat = wgpu::TextureFormat::OpaqueYCbCrAndroid;
  } else {
    wgpu::TextureFormat wgpu_view_format =
        gpu::ToDawnTextureViewFormat(format, plane_index);
    if (wgpu_view_format == wgpu::TextureFormat::Undefined) {
      return dawn_texture_info;
    }
    // For multiplanar shared image, we don't know the real texture format until
    // the promise image is fulfilled, so set the fFormat to Undefined for now.
    dawn_texture_info.fFormat = format.is_multi_plane()
                                    ? wgpu::TextureFormat::Undefined
                                    : wgpu_view_format;
    dawn_texture_info.fViewFormat = wgpu_view_format;
  }
  // The aspect is always defaulted to all as multiplanar copies are not
  // needed by the display compositor.
  // TODO(324422644): set fAspect to Undefined for multiplanar format.
  dawn_texture_info.fAspect = wgpu::TextureAspect::All;
  // For promise textures, just need TextureBinding usage for sampling
  // except for dcomp scanout which needs rendering and copy usages as well.
  dawn_texture_info.fUsage = wgpu::TextureUsage::TextureBinding;
  dawn_texture_info.fMipmapped = skgpu::Mipmapped::kNo;
#if BUILDFLAG(ENABLE_VULKAN)
  if (ycbcr_info) {
    // Populate the YCbCr info of the DawnTextureInfo from the Chromium info.
    dawn_texture_info.fYcbcrVkDescriptor =
        ToDawnYCbCrVkDescriptor(ycbcr_info.value());
  }
#endif
  return dawn_texture_info;
}
#endif

#if BUILDFLAG(SKIA_USE_GRAPHITE_VULKAN)
skgpu::graphite::VulkanTextureInfo GraphiteVulkanPromiseTextureInfo(
    viz::SharedImageFormat format,
    const gfx::ColorSpace& color_space,
    std::optional<VulkanYCbCrInfo> ycbcr_info,
    int plane_index) {
  VkFormat vk_format;
  if (ycbcr_info && ycbcr_info->external_format != 0) {
    vk_format = VK_FORMAT_UNDEFINED;
  } else if (format.PrefersExternalSampler()) {
    vk_format = ToVkFormatExternalSampler(format);
  } else {
    vk_format = ToVkFormat(format, plane_index);
  }

  skgpu::VulkanYcbcrConversionInfo ycbcr;
  if (ycbcr_info) {
    // If YCbCR info is provided it must already have format_features defined
    // as VkPhysicalDevice isn't provided to look it up.
    CHECK_NE(ycbcr_info->format_features, 0u);
    ycbcr = CreateVulkanYcbcrConversionInfo(
        /*physical_device=*/VK_NULL_HANDLE, VK_IMAGE_TILING_OPTIMAL, vk_format,
        format, color_space, ycbcr_info);
  }

  VkImageCreateFlags create_flags = 0;
  // For promise textures, Skia just needs SAMPLED usage for sampling.
  VkImageUsageFlags usage_flags = VK_IMAGE_USAGE_SAMPLED_BIT;

  skgpu::graphite::VulkanTextureInfo imageInfo(
      VK_SAMPLE_COUNT_1_BIT, skgpu::Mipmapped::kNo, create_flags, vk_format,
      VK_IMAGE_TILING_OPTIMAL, usage_flags, VK_SHARING_MODE_EXCLUSIVE,
      VK_IMAGE_ASPECT_COLOR_BIT, ycbcr);

  return imageInfo;
}
#endif

}  // namespace

skgpu::graphite::TextureInfo GraphitePromiseTextureInfo(
    GrContextType gr_context_type,
    viz::SharedImageFormat format,
    const gfx::ColorSpace& color_space,
    std::optional<VulkanYCbCrInfo> ycbcr_info,
    int plane_index) {
#if BUILDFLAG(SKIA_USE_DAWN)
  if (gr_context_type == GrContextType::kGraphiteDawn) {
    return skgpu::graphite::TextureInfos::MakeDawn(
        GraphiteDawnPromiseTextureInfo(format, ycbcr_info, plane_index));
  }
#endif
#if BUILDFLAG(SKIA_USE_GRAPHITE_VULKAN)
  if (gr_context_type == GrContextType::kGraphiteVulkan) {
    return skgpu::graphite::TextureInfos::MakeVulkan(
        GraphiteVulkanPromiseTextureInfo(format, color_space, ycbcr_info,
                                         plane_index));
  }
#endif
  NOTREACHED();
}

#if BUILDFLAG(ENABLE_VULKAN) && BUILDFLAG(SKIA_USE_DAWN)
wgpu::YCbCrVkDescriptor ToDawnYCbCrVkDescriptor(
    const VulkanYCbCrInfo& ycbcr_info) {
  wgpu::YCbCrVkDescriptor ycbcr_desc = {};

  ycbcr_desc.vkFormat = ycbcr_info.image_format;
  ycbcr_desc.vkYCbCrModel = ycbcr_info.suggested_ycbcr_model;
  ycbcr_desc.vkYCbCrRange = ycbcr_info.suggested_ycbcr_range;
  ycbcr_desc.vkXChromaOffset = ycbcr_info.suggested_xchroma_offset;
  ycbcr_desc.vkYChromaOffset = ycbcr_info.suggested_ychroma_offset;
  ycbcr_desc.vkChromaFilter =
      ycbcr_info.format_features &
              VK_FORMAT_FEATURE_SAMPLED_IMAGE_YCBCR_CONVERSION_LINEAR_FILTER_BIT
          ? wgpu::FilterMode::Linear
          : wgpu::FilterMode::Nearest;
  ycbcr_desc.externalFormat = ycbcr_info.external_format;

  // NOTE: Chromium does not use this feature.
  ycbcr_desc.forceExplicitReconstruction = false;

  return ycbcr_desc;
}
#endif

#if BUILDFLAG(SKIA_USE_DAWN)
skgpu::graphite::DawnTextureInfo DawnBackendTextureInfo(
    viz::SharedImageFormat format,
    bool readonly,
    bool is_yuv_plane,
    int plane_index,
    int array_slice,
    bool scanout_dcomp_surface,
    bool supports_multiplanar_rendering,
    bool supports_multiplanar_copy) {
  skgpu::graphite::DawnTextureInfo dawn_texture_info;
  dawn_texture_info.fSampleCount = skgpu::graphite::SampleCount::k1;

  if (format.PrefersExternalSampler()) {
    dawn_texture_info.fFormat = wgpu::TextureFormat::OpaqueYCbCrAndroid;
    dawn_texture_info.fViewFormat = wgpu::TextureFormat::OpaqueYCbCrAndroid;
    dawn_texture_info.fAspect = wgpu::TextureAspect::All;
  } else {
    wgpu::TextureFormat wgpu_view_format =
        ToDawnTextureViewFormat(format, plane_index);
    if (wgpu_view_format == wgpu::TextureFormat::Undefined) {
      return dawn_texture_info;
    }
    dawn_texture_info.fFormat =
        is_yuv_plane ? ToDawnFormat(format) : wgpu_view_format;
    dawn_texture_info.fViewFormat = wgpu_view_format;
    dawn_texture_info.fAspect = ToDawnTextureAspect(is_yuv_plane, plane_index);
  }
  dawn_texture_info.fUsage = SupportedDawnTextureUsage(
      format, is_yuv_plane, scanout_dcomp_surface,
      supports_multiplanar_rendering, supports_multiplanar_copy);
  if (readonly) {
    constexpr wgpu::TextureUsage kReadOnlyTextureUsage =
        wgpu::TextureUsage::CopySrc | wgpu::TextureUsage::TextureBinding;
    dawn_texture_info.fUsage &= kReadOnlyTextureUsage;
  }
  dawn_texture_info.fMipmapped = skgpu::Mipmapped::kNo;
  dawn_texture_info.fSlice = array_slice;
  return dawn_texture_info;
}
#endif

skgpu::graphite::TextureInfo FallbackGraphiteBackendTextureInfo(
    const skgpu::graphite::TextureInfo& texture_info) {
#if BUILDFLAG(SKIA_USE_DAWN)
  skgpu::graphite::DawnTextureInfo dawn_info;
  if (skgpu::graphite::TextureInfos::GetDawnTextureInfo(texture_info,
                                                        &dawn_info)) {
    // Fallback image needs to be renderable in order to draw to it.
    dawn_info.fUsage |= wgpu::TextureUsage::RenderAttachment;
    if (dawn_info.fFormat == wgpu::TextureFormat::Undefined) {
      // For multiplanar textures, the fFormat of promise images is Undefined,
      // so the fViewFormat should be used to create fallback textures.
      dawn_info.fFormat = dawn_info.fViewFormat;
      dawn_info.fAspect = wgpu::TextureAspect::All;
    }
    return skgpu::graphite::TextureInfos::MakeDawn(dawn_info);
  }
#endif
#if BUILDFLAG(SKIA_USE_GRAPHITE_VULKAN)
  skgpu::graphite::VulkanTextureInfo vk_info;
  if (skgpu::graphite::TextureInfos::GetVulkanTextureInfo(texture_info,
                                                          &vk_info)) {
    // Fallback image needs to be renderable in order to draw to it.
    vk_info.fImageUsageFlags |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
    vk_info.fAspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    return skgpu::graphite::TextureInfos::MakeVulkan(vk_info);
  }
#endif
  return texture_info;
}

}  // namespace gpu
