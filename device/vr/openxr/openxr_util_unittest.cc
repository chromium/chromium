// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/vr/openxr/openxr_util.h"

#include "device/vr/public/mojom/vr_service.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/openxr/src/include/openxr/openxr.h"
#include "ui/gfx/geometry/vector3d_f.h"

namespace device {

TEST(OpenXrUtilTest, ToMojomVelocity) {
  XrSpaceVelocity velocity = {XR_TYPE_SPACE_VELOCITY};
  velocity.linearVelocity = {1, 2, 3};
  velocity.angularVelocity = {4, 5, 6};
  velocity.velocityFlags =
      XR_SPACE_VELOCITY_LINEAR_VALID_BIT | XR_SPACE_VELOCITY_ANGULAR_VALID_BIT;

  mojom::XRVelocityPtr mojo_velocity = ToMojomVelocity(velocity);
  ASSERT_TRUE(mojo_velocity);
  EXPECT_EQ(mojo_velocity->linear, gfx::Vector3dF(1, 2, 3));
  EXPECT_EQ(mojo_velocity->angular, gfx::Vector3dF(4, 5, 6));
}

TEST(OpenXrUtilTest, ToMojomVelocityKeepsOnlyValidVelocities) {
  XrSpaceVelocity velocity = {XR_TYPE_SPACE_VELOCITY};
  velocity.linearVelocity = {1, 2, 3};
  velocity.angularVelocity = {4, 5, 6};
  velocity.velocityFlags = XR_SPACE_VELOCITY_ANGULAR_VALID_BIT;

  mojom::XRVelocityPtr mojo_velocity = ToMojomVelocity(velocity);
  ASSERT_TRUE(mojo_velocity);
  EXPECT_FALSE(mojo_velocity->linear);
  EXPECT_EQ(mojo_velocity->angular, gfx::Vector3dF(4, 5, 6));
}

TEST(OpenXrUtilTest, ToMojomVelocityWithoutValidVelocities) {
  XrSpaceVelocity velocity = {XR_TYPE_SPACE_VELOCITY};
  velocity.linearVelocity = {1, 2, 3};
  velocity.angularVelocity = {4, 5, 6};
  velocity.velocityFlags = 0;

  EXPECT_FALSE(ToMojomVelocity(velocity));
}

}  // namespace device
