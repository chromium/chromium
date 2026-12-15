// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gl/gl_switches.h"

#include <cstdint>

#include "testing/gtest/include/gtest/gtest.h"

namespace features {

namespace {

TEST(GlSwitchesTest, ReconstructVulkanDriverVersionQualcomm) {
  constexpr uint32_t kVendorQualcomm = 0x5143;
  // Legacy Qualcomm driver stores the raw 31-bit value in `minor` when
  // `major == 0`; ensure it is returned verbatim without shifting or
  // overflowing bit 31 into >= 512.444.0 (0x801BC000).
  constexpr uint32_t kLegacyQualcommVersion = 0x00080200U;
  constexpr uint32_t kAdreno630MinVersion = (512U << 22) | (444U << 12);
  uint32_t reconstructed = ReconstructVulkanDriverVersionForTesting(
      kVendorQualcomm, /*major=*/0, kLegacyQualcommVersion, /*sub_minor=*/0,
      /*patch=*/0);
  EXPECT_EQ(reconstructed, kLegacyQualcommVersion);
  EXPECT_LT(reconstructed, kAdreno630MinVersion);

  // Modern Qualcomm encoding (bit 31 set, ANGLE sets major = 512).
  EXPECT_EQ(ReconstructVulkanDriverVersionForTesting(
                kVendorQualcomm, /*major=*/512, /*minor=*/445, /*sub_minor=*/0,
                /*patch=*/0),
            (512U << 22) | (445U << 12));
}

TEST(GlSwitchesTest, ReconstructVulkanDriverVersionGenericAndArm) {
  constexpr uint32_t kVendorARM = 0x13B5;
  EXPECT_EQ(ReconstructVulkanDriverVersionForTesting(
                kVendorARM, /*major=*/41, /*minor=*/0, /*sub_minor=*/0,
                /*patch=*/0),
            41U << 22);
  EXPECT_EQ(ReconstructVulkanDriverVersionForTesting(
                kVendorARM, /*major=*/18, /*minor=*/5, /*sub_minor=*/3,
                /*patch=*/0),
            (18U << 22) | (5U << 12) | 3U);

  // Out-of-range fields are masked cleanly to 10/10/12 bits.
  EXPECT_EQ(ReconstructVulkanDriverVersionForTesting(
                kVendorARM, /*major=*/1, /*minor=*/0xFFFFU,
                /*sub_minor=*/0xFFFFU, /*patch=*/0),
            (1U << 22) | (0x3FFU << 12) | 0xFFFU);

  constexpr uint32_t kVendorIntel = 0x8086;
  EXPECT_EQ(ReconstructVulkanDriverVersionForTesting(
                kVendorIntel, /*major=*/23, /*minor=*/2, /*sub_minor=*/1,
                /*patch=*/0),
            (23U << 22) | (2U << 12) | 1U);
}

TEST(GlSwitchesTest, ReconstructVulkanDriverVersionVendorSpecific) {
  constexpr uint32_t kVendorNVIDIA = 0x10DE;
  EXPECT_EQ(ReconstructVulkanDriverVersionForTesting(
                kVendorNVIDIA, /*major=*/535, /*minor=*/113, /*sub_minor=*/1,
                /*patch=*/2),
            (535U << 22) | (113U << 14) | (1U << 6) | 2U);

  constexpr uint32_t kVendorApple = 0x106B;
  EXPECT_EQ(ReconstructVulkanDriverVersionForTesting(
                kVendorApple, /*major=*/1, /*minor=*/2, /*sub_minor=*/0,
                /*patch=*/3),
            10203U);
}

}  // namespace

}  // namespace features
