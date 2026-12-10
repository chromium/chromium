// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gfx/color_space_win.h"

#include <dxgicommon.h>
#include <dxgiformat.h>

#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/color_space.h"

namespace gfx {
namespace {

using PrimaryID = ColorSpace::PrimaryID;
using TransferID = ColorSpace::TransferID;
using MatrixID = ColorSpace::MatrixID;
using RangeID = ColorSpace::RangeID;

TEST(ColorSpaceWinTest, CanConvertToDXGIColorSpaceSupported) {
  // Standard BT.709 YUV.
  EXPECT_TRUE(
      ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace::CreateREC709()));
  EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace(
      PrimaryID::BT709, TransferID::SRGB, MatrixID::BT709, RangeID::LIMITED)));
  EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace(
      PrimaryID::BT709, TransferID::BT709, MatrixID::BT709, RangeID::FULL)));
  EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace(
      PrimaryID::BT709, TransferID::BT709, MatrixID::BT709, RangeID::DERIVED)));

  // BT.709 primaries + BT.601 matrix is supported in full range only
  // (DXGI_COLOR_SPACE_YCBCR_FULL_G22_NONE_P709_X601).
  EXPECT_TRUE(
      ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace::CreateJpeg()));
  EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace(
      PrimaryID::BT709, TransferID::BT709, MatrixID::BT470BG, RangeID::FULL)));

  // Standard BT.601 YUV (SMPTE 170M and BT.470BG).
  EXPECT_TRUE(
      ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace::CreateREC601()));
  EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::SMPTE170M, TransferID::SMPTE170M,
                 MatrixID::SMPTE170M, RangeID::FULL)));
  EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT470BG, TransferID::BT709, MatrixID::BT470BG,
                 RangeID::LIMITED)));
  EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT470BG, TransferID::SMPTE170M, MatrixID::SMPTE170M,
                 RangeID::LIMITED)));

  // BT.2020 SDR and HDR.
  EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT2020, TransferID::BT2020_10, MatrixID::BT2020_NCL,
                 RangeID::LIMITED)));
  EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT2020, TransferID::BT2020_12, MatrixID::BT2020_NCL,
                 RangeID::FULL)));
  EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT2020, TransferID::PQ, MatrixID::BT2020_NCL,
                 RangeID::LIMITED)));
  EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT2020, TransferID::HLG, MatrixID::BT2020_NCL,
                 RangeID::LIMITED)));
  EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT2020, TransferID::HLG, MatrixID::BT2020_NCL,
                 RangeID::FULL)));

  // Standard RGB color spaces.
  EXPECT_TRUE(
      ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace::CreateSRGB()));
  EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace::CreateSRGBLinear()));
  EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace::CreateSCRGBLinear80Nits()));
  EXPECT_TRUE(
      ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace::CreateHDR10()));
  EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace(
      PrimaryID::BT709, TransferID::SRGB, MatrixID::RGB, RangeID::LIMITED)));

  // Completely unspecified video ColorSpace() defaults to Rec. 709.
  EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace()));
}

TEST(ColorSpaceWinTest,
     CanConvertToDXGIColorSpaceRejectsMismatchedPrimaryAndMatrix) {
  // BT.709 primaries with BT.601 matrix has no limited-range DXGI color space.
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT709, TransferID::SRGB, MatrixID::SMPTE170M,
                 RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT709, TransferID::BT709, MatrixID::SMPTE170M,
                 RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT709, TransferID::SRGB, MatrixID::BT470BG,
                 RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT709, TransferID::SRGB, MatrixID::SMPTE170M,
                 RangeID::DERIVED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT709, TransferID::SRGB, MatrixID::SMPTE170M,
                 RangeID::INVALID)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::INVALID, TransferID::INVALID, MatrixID::SMPTE170M,
                 RangeID::LIMITED)));

  // BT.709 primaries with non-709/601 matrices.
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT709, TransferID::BT709, MatrixID::BT2020_NCL,
                 RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT709, TransferID::BT709, MatrixID::SMPTE240M,
                 RangeID::LIMITED)));

  // BT.601 primaries with non-601 matrices.
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::SMPTE170M, TransferID::SMPTE170M, MatrixID::BT709,
                 RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT470BG, TransferID::BT709, MatrixID::BT709,
                 RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::SMPTE170M, TransferID::SMPTE170M,
                 MatrixID::BT2020_NCL, RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::SMPTE170M, TransferID::SMPTE170M, MatrixID::INVALID,
                 RangeID::LIMITED)));

  // BT.2020 primaries with non-BT.2020 matrices.
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT2020, TransferID::BT2020_10, MatrixID::BT709,
                 RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT2020, TransferID::PQ, MatrixID::SMPTE170M,
                 RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT2020, TransferID::BT2020_10, MatrixID::INVALID,
                 RangeID::LIMITED)));
}

TEST(ColorSpaceWinTest,
     CanConvertToDXGIColorSpaceRejectsUnsupportedComponents) {
  // Unsupported matrices.
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace(
      PrimaryID::BT709, TransferID::BT709, MatrixID::YCOCG, RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace(
      PrimaryID::BT709, TransferID::BT709, MatrixID::GBR, RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace(
      PrimaryID::BT709, TransferID::BT709, MatrixID::FCC, RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace(
      PrimaryID::BT2020, TransferID::PQ, MatrixID::YDZDX, RangeID::LIMITED)));

  // Unsupported primaries.
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace(
      PrimaryID::P3, TransferID::SRGB, MatrixID::BT709, RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT470M, TransferID::BT709, MatrixID::SMPTE170M,
                 RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::SMPTE240M, TransferID::SMPTE240M,
                 MatrixID::SMPTE240M, RangeID::LIMITED)));

  // Unsupported transfers.
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT709, TransferID::LINEAR, MatrixID::BT709,
                 RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT709, TransferID::GAMMA22, MatrixID::BT709,
                 RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT470BG, TransferID::GAMMA28, MatrixID::BT470BG,
                 RangeID::LIMITED)));

  // HDR transfers require BT.2020 primaries in DXGI, and PQ is studio-only.
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace(
      PrimaryID::BT709, TransferID::PQ, MatrixID::BT709, RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace(
      PrimaryID::BT709, TransferID::HLG, MatrixID::BT709, RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::SMPTE170M, TransferID::PQ, MatrixID::SMPTE170M,
                 RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace(
      PrimaryID::BT2020, TransferID::PQ, MatrixID::BT2020_NCL, RangeID::FULL)));

  // Unsupported RGB color spaces (P3, extended sRGB, HLG RGB, BT.709 PQ RGB).
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace::CreateDisplayP3D65()));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace::CreateExtendedSRGB()));
  EXPECT_FALSE(
      ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace::CreateHLG()));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace(
      PrimaryID::BT709, TransferID::PQ, MatrixID::RGB, RangeID::FULL)));

  // Partially invalid color spaces are rejected because GetDXGIColorSpace()
  // treats any !IsValid() color space as sRGB.
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::INVALID, TransferID::INVALID, MatrixID::BT709,
                 RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(
      ColorSpace(PrimaryID::BT709, TransferID::BT709, MatrixID::INVALID,
                 RangeID::LIMITED)));
  EXPECT_FALSE(ColorSpaceWin::CanConvertToDXGIColorSpace(ColorSpace(
      PrimaryID::BT709, TransferID::BT709, MatrixID::BT709, RangeID::INVALID)));
}

TEST(ColorSpaceWinTest, DXGIColorSpaceRoundTrip) {
  constexpr DXGI_COLOR_SPACE_TYPE kRoundTripValues[] = {
      DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709,
      DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709,
      DXGI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P709,
      DXGI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P2020,
      DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020,
      DXGI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020,
      DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P2020,
      DXGI_COLOR_SPACE_YCBCR_FULL_G22_NONE_P709_X601,
      DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601,
      DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601,
      DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709,
      DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709,
      DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_TOPLEFT_P2020,
      DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P2020,
      DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_TOPLEFT_P2020,
      DXGI_COLOR_SPACE_YCBCR_STUDIO_GHLG_TOPLEFT_P2020,
      DXGI_COLOR_SPACE_YCBCR_FULL_GHLG_TOPLEFT_P2020,
  };

  for (DXGI_COLOR_SPACE_TYPE dxgi_cs : kRoundTripValues) {
    const ColorSpace cs = ColorSpaceWin::FromDXGIColorSpace(dxgi_cs);
    ASSERT_TRUE(cs.IsValid());
    EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(cs), dxgi_cs);
    EXPECT_TRUE(ColorSpaceWin::CanConvertToDXGIColorSpace(cs));
  }
}

TEST(ColorSpaceWinTest, GetDXGIColorSpaceRGB) {
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(ColorSpace()),
            DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(ColorSpace::CreateSRGB()),
            DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(ColorSpace::CreateSRGBLinear()),
            DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709);
  EXPECT_EQ(
      ColorSpaceWin::GetDXGIColorSpace(ColorSpace::CreateSCRGBLinear80Nits()),
      DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709);
  EXPECT_EQ(
      ColorSpaceWin::GetDXGIColorSpace(ColorSpace(
          PrimaryID::BT709, TransferID::SRGB, MatrixID::RGB, RangeID::LIMITED)),
      DXGI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P709);
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(ColorSpace::CreateHDR10()),
            DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
  EXPECT_EQ(
      ColorSpaceWin::GetDXGIColorSpace(ColorSpace(
          PrimaryID::BT2020, TransferID::PQ, MatrixID::RGB, RangeID::LIMITED)),
      DXGI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020);
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(
                ColorSpace(PrimaryID::BT2020, TransferID::BT2020_10,
                           MatrixID::RGB, RangeID::FULL)),
            DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P2020);
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(
                ColorSpace(PrimaryID::BT2020, TransferID::BT2020_10,
                           MatrixID::RGB, RangeID::LIMITED)),
            DXGI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P2020);

  // force_yuv converts RGB color spaces into corresponding YCbCr DXGI values.
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(ColorSpace::CreateSRGB(),
                                             /*force_yuv=*/true),
            DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709);
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(ColorSpace::CreateHDR10(),
                                             /*force_yuv=*/true),
            DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_TOPLEFT_P2020);
}

TEST(ColorSpaceWinTest, GetDXGIColorSpaceYUV) {
  // BT.709.
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(ColorSpace::CreateREC709()),
            DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709);
  EXPECT_EQ(
      ColorSpaceWin::GetDXGIColorSpace(ColorSpace(
          PrimaryID::BT709, TransferID::BT709, MatrixID::BT709, RangeID::FULL)),
      DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709);
  // Full-range BT.709 matrix with SMPTE 170M transfer still uses P709 matrix.
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(
                ColorSpace(PrimaryID::BT709, TransferID::SMPTE170M,
                           MatrixID::BT709, RangeID::FULL)),
            DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709);

  // Full-range BT.709 primaries with BT.601 matrix (sYCC / JPEG).
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(ColorSpace::CreateJpeg()),
            DXGI_COLOR_SPACE_YCBCR_FULL_G22_NONE_P709_X601);
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(
                ColorSpace(PrimaryID::BT709, TransferID::BT709,
                           MatrixID::BT470BG, RangeID::FULL)),
            DXGI_COLOR_SPACE_YCBCR_FULL_G22_NONE_P709_X601);

  // BT.601.
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(ColorSpace::CreateREC601()),
            DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601);
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(
                ColorSpace(PrimaryID::SMPTE170M, TransferID::SMPTE170M,
                           MatrixID::SMPTE170M, RangeID::FULL)),
            DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601);
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(
                ColorSpace(PrimaryID::BT470BG, TransferID::BT709,
                           MatrixID::BT470BG, RangeID::LIMITED)),
            DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601);
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(
                ColorSpace(PrimaryID::BT470BG, TransferID::BT709,
                           MatrixID::BT470BG, RangeID::FULL)),
            DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601);

  // BT.2020.
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(
                ColorSpace(PrimaryID::BT2020, TransferID::BT2020_10,
                           MatrixID::BT2020_NCL, RangeID::LIMITED)),
            DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_TOPLEFT_P2020);
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(
                ColorSpace(PrimaryID::BT2020, TransferID::BT2020_10,
                           MatrixID::BT2020_NCL, RangeID::FULL)),
            DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P2020);
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(
                ColorSpace(PrimaryID::BT2020, TransferID::PQ,
                           MatrixID::BT2020_NCL, RangeID::LIMITED)),
            DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_TOPLEFT_P2020);
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(
                ColorSpace(PrimaryID::BT2020, TransferID::PQ,
                           MatrixID::BT2020_NCL, RangeID::FULL)),
            DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_TOPLEFT_P2020);
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(
                ColorSpace(PrimaryID::BT2020, TransferID::HLG,
                           MatrixID::BT2020_NCL, RangeID::LIMITED)),
            DXGI_COLOR_SPACE_YCBCR_STUDIO_GHLG_TOPLEFT_P2020);
  EXPECT_EQ(ColorSpaceWin::GetDXGIColorSpace(
                ColorSpace(PrimaryID::BT2020, TransferID::HLG,
                           MatrixID::BT2020_NCL, RangeID::FULL)),
            DXGI_COLOR_SPACE_YCBCR_FULL_GHLG_TOPLEFT_P2020);
}

TEST(ColorSpaceWinTest, GetDXGIFormat) {
  EXPECT_EQ(ColorSpaceWin::GetDXGIFormat(ColorSpace::CreateSRGB()),
            DXGI_FORMAT_B8G8R8A8_UNORM);
  EXPECT_EQ(ColorSpaceWin::GetDXGIFormat(ColorSpace::CreateREC709()),
            DXGI_FORMAT_B8G8R8A8_UNORM);
  EXPECT_EQ(ColorSpaceWin::GetDXGIFormat(ColorSpace::CreateHDR10()),
            DXGI_FORMAT_R10G10B10A2_UNORM);
  EXPECT_EQ(ColorSpaceWin::GetDXGIFormat(ColorSpace::CreateSRGBLinear()),
            DXGI_FORMAT_R16G16B16A16_FLOAT);
  EXPECT_EQ(ColorSpaceWin::GetDXGIFormat(ColorSpace::CreateHLG()),
            DXGI_FORMAT_R16G16B16A16_FLOAT);
}

}  // namespace
}  // namespace gfx
