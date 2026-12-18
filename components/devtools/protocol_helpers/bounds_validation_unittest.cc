// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/devtools/protocol_helpers/bounds_validation.h"

#include <limits>
#include <optional>

#include "build/build_config.h"
#include "components/devtools/protocol_helpers/bounds_constants.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/inspector_protocol/crdtp/dispatch.h"

namespace devtools::protocol_helpers {
namespace {

using ::testing::HasSubstr;

TEST(BoundsValidationTest, WindowBoundsValidCases) {
  EXPECT_TRUE(
      ValidateWindowBounds(0, 0, 0, 0, /*min_dimension=*/0).IsSuccess());
  EXPECT_TRUE(ValidateWindowBounds(-kMaxWindowCoordinate, -kMaxWindowCoordinate,
                                   800, kMaxWindowDimension)
                  .IsSuccess());
  EXPECT_TRUE(ValidateWindowBounds(kMaxWindowCoordinate, kMaxWindowCoordinate,
                                   16384, 16384, /*min_dimension=*/1,
                                   "Contents")
                  .IsSuccess());
  EXPECT_TRUE(ValidateWindowBounds(std::nullopt, std::nullopt,
                                   kMaxWindowDimension, std::nullopt,
                                   /*min_dimension=*/0, "Window", 800, 600)
                  .IsSuccess());
  EXPECT_TRUE(ValidateWindowBounds(std::nullopt, std::nullopt,
                                   kMaxWindowDimension, 2048,
                                   /*min_dimension=*/0, "Window")
                  .IsSuccess());
}

TEST(BoundsValidationTest, WindowBoundsInvalidCases) {
  {
    crdtp::DispatchResponse response = ValidateWindowBounds(
        -kMaxWindowCoordinate - 1, std::nullopt, std::nullopt, std::nullopt);
    EXPECT_EQ(crdtp::DispatchCode::INVALID_PARAMS, response.Code());
    EXPECT_THAT(response.Message(), HasSubstr("Window 'left'"));
  }
  {
    crdtp::DispatchResponse response = ValidateWindowBounds(
        std::nullopt, kMaxWindowCoordinate + 1, std::nullopt, std::nullopt);
    EXPECT_EQ(crdtp::DispatchCode::INVALID_PARAMS, response.Code());
    EXPECT_THAT(response.Message(), HasSubstr("Window 'top'"));
  }
  {
    crdtp::DispatchResponse response =
        ValidateWindowBounds(std::nullopt, std::nullopt, -1, std::nullopt);
    EXPECT_EQ(crdtp::DispatchCode::INVALID_PARAMS, response.Code());
    EXPECT_THAT(response.Message(), HasSubstr("Window 'width'"));
  }
  {
    crdtp::DispatchResponse response = ValidateWindowBounds(
        std::nullopt, std::nullopt, 0, std::nullopt, /*min_dimension=*/1);
    EXPECT_EQ(crdtp::DispatchCode::INVALID_PARAMS, response.Code());
    EXPECT_THAT(response.Message(), HasSubstr("Window 'width'"));
  }
  {
    crdtp::DispatchResponse response = ValidateWindowBounds(
        std::nullopt, std::nullopt, std::nullopt, kMaxWindowDimension + 1,
        /*min_dimension=*/1, "Contents");
    EXPECT_EQ(crdtp::DispatchCode::INVALID_PARAMS, response.Code());
    EXPECT_THAT(response.Message(), HasSubstr("Contents 'height'"));
  }
  {
    crdtp::DispatchResponse response =
        ValidateWindowBounds(std::nullopt, std::nullopt, 32768, 32768,
                             /*min_dimension=*/1, "Contents");
    EXPECT_EQ(crdtp::DispatchCode::INVALID_PARAMS, response.Code());
    EXPECT_THAT(response.Message(), HasSubstr("Contents area"));
  }
  {
    crdtp::DispatchResponse response =
        ValidateWindowBounds(std::nullopt, std::nullopt, 16385, std::nullopt,
                             /*min_dimension=*/0, "Window", 800, 16384);
    EXPECT_EQ(crdtp::DispatchCode::INVALID_PARAMS, response.Code());
    EXPECT_THAT(response.Message(), HasSubstr("Window area"));
  }
}

TEST(BoundsValidationTest, ScreenGeometryValidCases) {
  EXPECT_TRUE(
      ValidateScreenGeometry(-kMaxScreenCoordinate, kMaxScreenCoordinate,
                             kMaxScreenDimension, kMaxScreenDimension, 0, 0,
                             kMaxScreenDimension, kMaxScreenDimension, 1.0)
          .IsSuccess());
  EXPECT_TRUE(ValidateScreenGeometry(std::nullopt, std::nullopt,
                                     kMaxScreenDimension, kMaxScreenDimension,
                                     std::nullopt, std::nullopt, std::nullopt,
                                     std::nullopt, 2.0)
                  .IsSuccess());
#if !BUILDFLAG(IS_APPLE)
  EXPECT_TRUE(ValidateScreenGeometry(std::nullopt, std::nullopt,
                                     kMaxScreenDimension, kMaxScreenDimension,
                                     std::nullopt, std::nullopt, std::nullopt,
                                     std::nullopt, kMinDevicePixelRatio)
                  .IsSuccess());
  EXPECT_TRUE(ValidateScreenGeometry(std::nullopt, std::nullopt, std::nullopt,
                                     std::nullopt, std::nullopt, std::nullopt,
                                     std::nullopt, std::nullopt, 1.5)
                  .IsSuccess());
#endif
  EXPECT_TRUE(ValidateScreenGeometry(std::nullopt, std::nullopt, std::nullopt,
                                     std::nullopt, std::nullopt, std::nullopt,
                                     std::nullopt, std::nullopt,
                                     kMaxDevicePixelRatio)
                  .IsSuccess());
}

TEST(BoundsValidationTest, ScreenGeometryInvalidCases) {
  {
    crdtp::DispatchResponse response = ValidateScreenGeometry(
        -kMaxScreenCoordinate - 1, std::nullopt, std::nullopt, std::nullopt,
        std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt);
    EXPECT_EQ(crdtp::DispatchCode::INVALID_PARAMS, response.Code());
    EXPECT_THAT(response.Message(), HasSubstr("Screen 'left'"));
  }
  {
    crdtp::DispatchResponse response = ValidateScreenGeometry(
        std::nullopt, std::nullopt, kMaxScreenDimension + 1, std::nullopt,
        std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt);
    EXPECT_EQ(crdtp::DispatchCode::INVALID_PARAMS, response.Code());
    EXPECT_THAT(response.Message(), HasSubstr("Screen 'width'"));
  }
  {
    crdtp::DispatchResponse response = ValidateScreenGeometry(
        std::nullopt, std::nullopt, std::nullopt, std::nullopt, -1,
        std::nullopt, std::nullopt, std::nullopt, std::nullopt);
    EXPECT_EQ(crdtp::DispatchCode::INVALID_PARAMS, response.Code());
    EXPECT_THAT(response.Message(), HasSubstr("workAreaInsets"));
  }
  for (double invalid_dpr : {0.4, kMaxDevicePixelRatio + 1.0, 1.0e30,
                             std::numeric_limits<double>::infinity(),
                             std::numeric_limits<double>::quiet_NaN()}) {
    crdtp::DispatchResponse response = ValidateScreenGeometry(
        std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt,
        std::nullopt, std::nullopt, std::nullopt, invalid_dpr);
    EXPECT_EQ(crdtp::DispatchCode::INVALID_PARAMS, response.Code());
    EXPECT_THAT(response.Message(), HasSubstr("device pixel ratio"));
  }
#if BUILDFLAG(IS_APPLE)
  for (double non_integral_dpr : {kMinDevicePixelRatio, 1.5}) {
    crdtp::DispatchResponse response = ValidateScreenGeometry(
        std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt,
        std::nullopt, std::nullopt, std::nullopt, non_integral_dpr);
    EXPECT_EQ(crdtp::DispatchCode::INVALID_PARAMS, response.Code());
    EXPECT_THAT(response.Message(), HasSubstr("must be integral"));
  }
#endif
}

}  // namespace
}  // namespace devtools::protocol_helpers
