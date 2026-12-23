// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/v4l2/v4l2_utils.h"

#include <cstring>
#include <sstream>
#include <vector>

#include "base/compiler_specific.h"
#include "base/functional/bind.h"
#include "media/base/color_plane_layout.h"
#include "media/base/video_frame_layout.h"
#include "media/base/video_types.h"
#include "media/gpu/v4l2/v4l2_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/native_pixmap_handle.h"

namespace {

// Composes a v4l2_format of type V4L2_BUF_TYPE_VIDEO_OUTPUT.
v4l2_format V4L2FormatVideoOutput(uint32_t width,
                                  uint32_t height,
                                  uint32_t pixelformat,
                                  uint32_t field,
                                  uint32_t bytesperline,
                                  uint32_t sizeimage) {
  v4l2_format format = {};
  format.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
  struct v4l2_pix_format* pix = &format.fmt.pix;
  pix->width = width;
  pix->height = height;
  pix->pixelformat = pixelformat;
  pix->field = field;
  pix->bytesperline = bytesperline;
  pix->sizeimage = sizeimage;
  return format;
}

// Composes a v4l2_format of type V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE.
// If anything goes wrong, it returns v4l2_format with
// pix_mp.pixelformat = 0.
v4l2_format V4L2FormatVideoOutputMplane(uint32_t width,
                                        uint32_t height,
                                        uint32_t pixelformat,
                                        uint32_t field,
                                        std::vector<uint32_t> bytesperlines,
                                        std::vector<uint32_t> sizeimages) {
  v4l2_format format = {};
  format.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
  struct v4l2_pix_format_mplane* pix_mp = &format.fmt.pix_mp;
  if (bytesperlines.size() != sizeimages.size() ||
      bytesperlines.size() > static_cast<size_t>(VIDEO_MAX_PLANES)) {
    // Used to emit test error message.
    EXPECT_EQ(bytesperlines.size(), sizeimages.size());
    EXPECT_LE(bytesperlines.size(), static_cast<size_t>(VIDEO_MAX_PLANES));
    return format;
  }
  pix_mp->width = width;
  pix_mp->height = height;
  pix_mp->pixelformat = pixelformat;
  pix_mp->field = field;
  pix_mp->num_planes = bytesperlines.size();
  for (size_t i = 0; i < pix_mp->num_planes; ++i) {
    UNSAFE_TODO(pix_mp->plane_fmt[i]).bytesperline =
        UNSAFE_TODO(bytesperlines[i]);
    UNSAFE_TODO(pix_mp->plane_fmt[i]).sizeimage = UNSAFE_TODO(sizeimages[i]);
  }
  return format;
}

static std::string ModifierToHexString(uint64_t modifier) {
  std::stringstream stream;
  stream << "0x" << std::hex << modifier;
  return stream.str();
}

}  // namespace

namespace media {

// Test V4L2FormatToVideoFrameLayout with NV12 pixelformat, which has one buffer
// and two color planes.
TEST(V4L2UtilsTest, V4L2FormatToVideoFrameLayoutNV12) {
  auto layout = V4L2FormatToVideoFrameLayout(V4L2FormatVideoOutputMplane(
      300, 180, V4L2_PIX_FMT_NV12, V4L2_FIELD_ANY, {320}, {86400}));
  ASSERT_TRUE(layout.has_value());
  EXPECT_EQ(PIXEL_FORMAT_NV12, layout->format());
  EXPECT_EQ(gfx::Size(300, 180), layout->coded_size());
  std::vector<ColorPlaneLayout> expected_planes(
      {{320, 0u, 86400u}, {320, 57600u, 28800u}});
  EXPECT_EQ(expected_planes, layout->planes());
  EXPECT_EQ(layout->is_multi_planar(), false);
  std::ostringstream ostream;
  ostream << *layout;
  const std::string kNoModifierStr =
      ModifierToHexString(gfx::NativePixmapHandle::kNoModifier);
  EXPECT_EQ(
      ostream.str(),
      "VideoFrameLayout(format: PIXEL_FORMAT_NV12, coded_size: 300x180, "
      "planes (stride, offset, size): [(320, 0, 86400), (320, 57600, 28800)], "
      "is_multi_planar: 0, buffer_addr_align: 4096, modifier: " +
          kNoModifierStr + ")");
}

// Test V4L2FormatToVideoFrameLayout with NV12M pixelformat, which has two
// buffers and two color planes.
TEST(V4L2UtilsTest, V4L2FormatToVideoFrameLayoutNV12M) {
  auto layout = V4L2FormatToVideoFrameLayout(V4L2FormatVideoOutputMplane(
      300, 180, V4L2_PIX_FMT_NV12, V4L2_FIELD_ANY, {320, 320}, {57600, 28800}));
  ASSERT_TRUE(layout.has_value());
  EXPECT_EQ(PIXEL_FORMAT_NV12, layout->format());
  EXPECT_EQ(gfx::Size(300, 180), layout->coded_size());
  std::vector<ColorPlaneLayout> expected_planes(
      {{320, 0u, 57600u}, {320, 0u, 28800u}});
  EXPECT_EQ(expected_planes, layout->planes());
  EXPECT_EQ(layout->is_multi_planar(), true);
  std::ostringstream ostream;
  ostream << *layout;
  const std::string kNoModifierStr =
      ModifierToHexString(gfx::NativePixmapHandle::kNoModifier);
  EXPECT_EQ(
      ostream.str(),
      "VideoFrameLayout(format: PIXEL_FORMAT_NV12, coded_size: 300x180, "
      "planes (stride, offset, size): [(320, 0, 57600), (320, 0, 28800)], "
      "is_multi_planar: 1, buffer_addr_align: 4096, modifier: " +
          kNoModifierStr + ")");
}

// Test V4L2FormatToVideoFrameLayout with P010 pixelformat, which has one buffer
// and two color planes, like NV12 with two bytes per sample.
TEST(V4L2UtilsTest, V4L2FormatToVideoFrameLayoutP010) {
  auto layout = V4L2FormatToVideoFrameLayout(V4L2FormatVideoOutputMplane(
      300, 180, V4L2_PIX_FMT_P010, V4L2_FIELD_ANY, {640}, {172800}));
  ASSERT_TRUE(layout.has_value());
  EXPECT_EQ(PIXEL_FORMAT_P010LE, layout->format());
  EXPECT_EQ(gfx::Size(300, 180), layout->coded_size());
  std::vector<ColorPlaneLayout> expected_planes(
      {{640, 0u, 172800u}, {640, 115200u, 57600u}});
  EXPECT_EQ(expected_planes, layout->planes());
  EXPECT_EQ(layout->is_multi_planar(), false);
}

// Test V4L2FormatToVideoFrameLayout with YUV420 pixelformat, which has one
// buffer and three color planes.
TEST(V4L2UtilsTest, V4L2FormatToVideoFrameLayoutYUV420) {
  auto layout = V4L2FormatToVideoFrameLayout(V4L2FormatVideoOutputMplane(
      300, 180, V4L2_PIX_FMT_YUV420, V4L2_FIELD_ANY, {320}, {86400}));
  ASSERT_TRUE(layout.has_value());
  EXPECT_EQ(PIXEL_FORMAT_I420, layout->format());
  EXPECT_EQ(gfx::Size(300, 180), layout->coded_size());
  std::vector<ColorPlaneLayout> expected_planes(
      {{320, 0u, 86400}, {160, 57600u, 14400u}, {160, 72000u, 14400u}});
  EXPECT_EQ(expected_planes, layout->planes());
  std::ostringstream ostream;
  ostream << *layout;
  const std::string kNoModifierStr =
      ModifierToHexString(gfx::NativePixmapHandle::kNoModifier);
  EXPECT_EQ(ostream.str(),
            "VideoFrameLayout(format: PIXEL_FORMAT_I420, coded_size: 300x180, "
            "planes (stride, offset, size): [(320, 0, 86400), (160, 57600, "
            "14400), (160, 72000, 14400)], "
            "is_multi_planar: 0, buffer_addr_align: 4096, modifier: " +
                kNoModifierStr + ")");
}

// Test V4L2FormatToVideoFrameLayout with single planar v4l2_format.
// Expect an invalid VideoFrameLayout.
TEST(V4L2UtilsTest, V4L2FormatToVideoFrameLayoutNoMultiPlanar) {
  auto layout = V4L2FormatToVideoFrameLayout(V4L2FormatVideoOutput(
      300, 180, V4L2_PIX_FMT_NV12, V4L2_FIELD_ANY, 320, 86400));
  EXPECT_FALSE(layout.has_value());
}

// Test V4L2FormatToVideoFrameLayout with unsupported v4l2_format pixelformat,
// e.g. V4L2_PIX_FMT_NV16. Expect an invalid VideoFrameLayout.
TEST(V4L2UtilsTest, V4L2FormatToVideoFrameLayoutUnsupportedPixelformat) {
  auto layout = V4L2FormatToVideoFrameLayout(V4L2FormatVideoOutputMplane(
      300, 180, V4L2_PIX_FMT_NV16, V4L2_FIELD_ANY, {320}, {86400}));
  EXPECT_FALSE(layout.has_value());
}

// Test V4L2FormatToVideoFrameLayout with unsupported pixelformat which's
// #color planes > #buffers, e.g. V4L2_PIX_FMT_YUV422M.
// Expect an invalid VideoFrameLayout.
TEST(V4L2UtilsTest, V4L2FormatToVideoFrameLayoutUnsupportedStrideCalculation) {
  auto layout = V4L2FormatToVideoFrameLayout(V4L2FormatVideoOutputMplane(
      300, 180, V4L2_PIX_FMT_YUV422M, V4L2_FIELD_ANY, {320}, {86400}));
  EXPECT_FALSE(layout.has_value());
}

// Test V4L2FormatToVideoFrameLayout with wrong stride value (expect even).
// Expect an invalid VideoFrameLayout.
TEST(V4L2UtilsTest, V4L2FormatToVideoFrameLayoutWrongStrideValue) {
  auto layout = V4L2FormatToVideoFrameLayout(V4L2FormatVideoOutputMplane(
      300, 180, V4L2_PIX_FMT_YUV420, V4L2_FIELD_ANY, {319}, {86400}));
  EXPECT_FALSE(layout.has_value());
}

// Test GetNumPlanesOfV4L2PixFmt.
TEST(V4L2UtilsTest, GetNumPlanesOfV4L2PixFmt) {
  EXPECT_EQ(1u, GetNumPlanesOfV4L2PixFmt(V4L2_PIX_FMT_NV12));
  EXPECT_EQ(1u, GetNumPlanesOfV4L2PixFmt(V4L2_PIX_FMT_YUV420));
  EXPECT_EQ(1u, GetNumPlanesOfV4L2PixFmt(V4L2_PIX_FMT_YVU420));
  EXPECT_EQ(1u, GetNumPlanesOfV4L2PixFmt(V4L2_PIX_FMT_RGB32));

  EXPECT_EQ(2u, GetNumPlanesOfV4L2PixFmt(V4L2_PIX_FMT_NV12M));
  EXPECT_EQ(2u, GetNumPlanesOfV4L2PixFmt(V4L2_PIX_FMT_MT21C));

  EXPECT_EQ(3u, GetNumPlanesOfV4L2PixFmt(V4L2_PIX_FMT_YUV420M));
  EXPECT_EQ(3u, GetNumPlanesOfV4L2PixFmt(V4L2_PIX_FMT_YVU420M));
  EXPECT_EQ(3u, GetNumPlanesOfV4L2PixFmt(V4L2_PIX_FMT_YUV422M));
}

TEST(V4L2UtilsTest, GetSupportedMaxFramerateDiscrete) {
  auto ioctl_cb = base::BindRepeating([](int request, void* arg) -> int {
    EXPECT_EQ(request, static_cast<int>(VIDIOC_ENUM_FRAMEINTERVALS));
    auto* frmival = static_cast<v4l2_frmivalenum*>(arg);
    EXPECT_EQ(frmival->pixel_format, static_cast<uint32_t>(V4L2_PIX_FMT_H264));
    EXPECT_EQ(frmival->width, 1920u);
    EXPECT_EQ(frmival->height, 1080u);
    frmival->type = V4L2_FRMIVAL_TYPE_DISCRETE;
    switch (frmival->index) {
      case 0:
        frmival->discrete = {.numerator = 1, .denominator = 30};
        return kIoctlOk;
      case 1:
        frmival->discrete = {.numerator = 1001, .denominator = 60000};
        return kIoctlOk;
      case 2:
        frmival->discrete = {.numerator = 1, .denominator = 60};
        return kIoctlOk;
      default:
        return -1;
    }
  });

  EXPECT_EQ(GetSupportedMaxFramerate(ioctl_cb, V4L2_PIX_FMT_H264,
                                     gfx::Size(1920, 1080)),
            60u);
}

TEST(V4L2UtilsTest, GetSupportedMaxFramerateStepwiseAndContinuous) {
  int stepwise_calls = 0;
  auto stepwise_cb = base::BindRepeating(
      [](int* calls, int request, void* arg) -> int {
        ++(*calls);
        EXPECT_EQ(request, static_cast<int>(VIDIOC_ENUM_FRAMEINTERVALS));
        auto* frmival = static_cast<v4l2_frmivalenum*>(arg);
        EXPECT_EQ(frmival->index, 0u);
        frmival->type = V4L2_FRMIVAL_TYPE_STEPWISE;
        frmival->stepwise.min = {.numerator = 1, .denominator = 120};
        frmival->stepwise.max = {.numerator = 1, .denominator = 15};
        frmival->stepwise.step = {.numerator = 1, .denominator = 120};
        return kIoctlOk;
      },
      base::Unretained(&stepwise_calls));

  EXPECT_EQ(GetSupportedMaxFramerate(stepwise_cb, V4L2_PIX_FMT_VP8,
                                     gfx::Size(1280, 720)),
            120u);
  EXPECT_EQ(stepwise_calls, 1);

  int continuous_calls = 0;
  auto continuous_cb = base::BindRepeating(
      [](int* calls, int request, void* arg) -> int {
        ++(*calls);
        auto* frmival = static_cast<v4l2_frmivalenum*>(arg);
        frmival->type = V4L2_FRMIVAL_TYPE_CONTINUOUS;
        frmival->stepwise.min = {.numerator = 1, .denominator = 60};
        frmival->stepwise.max = {.numerator = 1, .denominator = 1};
        return kIoctlOk;
      },
      base::Unretained(&continuous_calls));

  EXPECT_EQ(GetSupportedMaxFramerate(continuous_cb, V4L2_PIX_FMT_VP9,
                                     gfx::Size(1920, 1080)),
            60u);
  EXPECT_EQ(continuous_calls, 1);
}

TEST(V4L2UtilsTest, GetSupportedMaxFramerateCapsAndRejectsInvalid) {
  auto very_high_fps_cb = base::BindRepeating([](int, void* arg) -> int {
    auto* frmival = static_cast<v4l2_frmivalenum*>(arg);
    frmival->type = V4L2_FRMIVAL_TYPE_STEPWISE;
    frmival->stepwise.min = {.numerator = 1, .denominator = 1000};
    return kIoctlOk;
  });
  EXPECT_EQ(GetSupportedMaxFramerate(very_high_fps_cb, V4L2_PIX_FMT_H264,
                                     gfx::Size(1280, 720)),
            300u);
  EXPECT_EQ(GetSupportedMaxFramerate(very_high_fps_cb, V4L2_PIX_FMT_H264,
                                     gfx::Size()),
            std::nullopt);

  auto invalid_intervals_cb = base::BindRepeating([](int, void* arg) -> int {
    auto* frmival = static_cast<v4l2_frmivalenum*>(arg);
    frmival->type = V4L2_FRMIVAL_TYPE_DISCRETE;
    switch (frmival->index) {
      case 0:
        frmival->discrete = {.numerator = 0, .denominator = 60};
        return kIoctlOk;
      case 1:
        frmival->discrete = {.numerator = 1, .denominator = 0};
        return kIoctlOk;
      case 2:
        frmival->discrete = {.numerator = 2, .denominator = 1};
        return kIoctlOk;
      default:
        return -1;
    }
  });
  EXPECT_EQ(GetSupportedMaxFramerate(invalid_intervals_cb, V4L2_PIX_FMT_H264,
                                     gfx::Size(1920, 1080)),
            std::nullopt);
}

TEST(V4L2UtilsTest,
     GetSupportedEncodeFramerateAndResolutionsFallbackOnUnsupported) {
  int ioctl_calls = 0;
  auto unsupported_cb = base::BindRepeating(
      [](int* calls, int, void*) -> int {
        ++(*calls);
        return -1;
      },
      base::Unretained(&ioctl_calls));

  const auto tiers = GetSupportedEncodeFramerateAndResolutions(
      unsupported_cb, V4L2_PIX_FMT_H264, gfx::Size(16, 16),
      gfx::Size(3840, 2160));
  EXPECT_EQ(tiers, (std::vector<EncodeFramerateAndResolution>{
                       {gfx::Size(3840, 2160), 30u}}));
  EXPECT_EQ(ioctl_calls, 1);
}

TEST(V4L2UtilsTest, GetSupportedEncodeFramerateAndResolutionsMultiTier) {
  auto tiered_cb = base::BindRepeating([](int, void* arg) -> int {
    auto* frmival = static_cast<v4l2_frmivalenum*>(arg);
    frmival->type = V4L2_FRMIVAL_TYPE_STEPWISE;
    const uint64_t pixels =
        static_cast<uint64_t>(frmival->width) * frmival->height;
    if (pixels <= 1280ull * 720ull) {
      frmival->stepwise.min = {.numerator = 1, .denominator = 120};
    } else if (pixels <= 1920ull * 1080ull) {
      frmival->stepwise.min = {.numerator = 1, .denominator = 60};
    } else {
      frmival->stepwise.min = {.numerator = 1, .denominator = 30};
    }
    return kIoctlOk;
  });

  const auto tiers = GetSupportedEncodeFramerateAndResolutions(
      tiered_cb, V4L2_PIX_FMT_H264, gfx::Size(1280, 720),
      gfx::Size(3840, 2160));
  EXPECT_EQ(tiers, (std::vector<EncodeFramerateAndResolution>{
                       {gfx::Size(1280, 720), 120u},
                       {gfx::Size(1920, 1080), 60u},
                       {gfx::Size(3840, 2160), 30u},
                   }));
}

TEST(V4L2UtilsTest,
     GetSupportedEncodeFramerateAndResolutionsPrunesDominatedTiers) {
  auto uniform_60fps_cb = base::BindRepeating([](int, void* arg) -> int {
    auto* frmival = static_cast<v4l2_frmivalenum*>(arg);
    frmival->type = V4L2_FRMIVAL_TYPE_STEPWISE;
    frmival->stepwise.min = {.numerator = 1, .denominator = 60};
    return kIoctlOk;
  });

  const auto tiers = GetSupportedEncodeFramerateAndResolutions(
      uniform_60fps_cb, V4L2_PIX_FMT_H264, gfx::Size(16, 16),
      gfx::Size(1920, 1088));
  EXPECT_EQ(tiers, (std::vector<EncodeFramerateAndResolution>{
                       {gfx::Size(1920, 1088), 60u}}));
}

TEST(
    V4L2UtilsTest,
    GetSupportedEncodeFramerateAndResolutionsPreserves30FpsFloorAnd16x10Tiers) {
  auto throughput_cb = base::BindRepeating([](int, void* arg) -> int {
    auto* frmival = static_cast<v4l2_frmivalenum*>(arg);
    frmival->type = V4L2_FRMIVAL_TYPE_STEPWISE;
    // Simulate a 1080p60 budget (124,416,000 pixels/sec): 1920x1200 gets 54 fps
    // and 2560x1440 gets 33 fps, while 3840x2160 (15 fps raw) keeps the 30 fps
    // baseline floor.
    const uint64_t pixels =
        static_cast<uint64_t>(frmival->width) * frmival->height;
    const uint32_t fps = static_cast<uint32_t>(124416000ull / pixels);
    frmival->stepwise.min = {.numerator = 1, .denominator = fps};
    return kIoctlOk;
  });

  const auto tiers = GetSupportedEncodeFramerateAndResolutions(
      throughput_cb, V4L2_PIX_FMT_H264, gfx::Size(1280, 720),
      gfx::Size(3840, 2160));
  EXPECT_EQ(tiers, (std::vector<EncodeFramerateAndResolution>{
                       {gfx::Size(1280, 720), 135u},
                       {gfx::Size(1280, 800), 121u},
                       {gfx::Size(1920, 1080), 60u},
                       {gfx::Size(1920, 1200), 54u},
                       {gfx::Size(2560, 1440), 33u},
                       {gfx::Size(3840, 2160), 30u},
                   }));
}

}  // namespace media
