// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/xr/xr_velocity.h"

#include "device/vr/public/mojom/vr_service.mojom-blink.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/transform.h"

namespace blink {
namespace {

constexpr float kEpsilon = 1e-5;

void ExpectNear(const gfx::Vector3dF& actual, const gfx::Vector3dF& expected) {
  EXPECT_NEAR(actual.x(), expected.x(), kEpsilon);
  EXPECT_NEAR(actual.y(), expected.y(), kEpsilon);
  EXPECT_NEAR(actual.z(), expected.z(), kEpsilon);
}

TEST(XRVelocityTest, At) {
  // A body spinning about z at 1 rad/s, with its origin moving along x.
  const XRVelocity velocity{{1, 0, 0}, {0, 0, 1}};

  const XRVelocity at_point = velocity.At({1, 2, 0}, {1, 1, 0});
  ExpectNear(at_point.linear, gfx::Vector3dF(0, 0, 0));
  ExpectNear(at_point.angular, gfx::Vector3dF(0, 0, 1));

  const XRVelocity at_origin = velocity.At({1, 1, 0}, {1, 1, 0});
  ExpectNear(at_origin.linear, gfx::Vector3dF(1, 0, 0));
}

TEST(XRVelocityTest, FromMojoNeedsBothVelocities) {
  EXPECT_FALSE(XRVelocityFromMojo(nullptr));

  auto mojo_velocity = device::mojom::blink::XRVelocity::New();
  mojo_velocity->linear = gfx::Vector3dF(1, 2, 3);
  EXPECT_FALSE(XRVelocityFromMojo(mojo_velocity.get()));

  mojo_velocity->angular = gfx::Vector3dF(4, 5, 6);
  std::optional<XRVelocity> velocity = XRVelocityFromMojo(mojo_velocity.get());
  ASSERT_TRUE(velocity);
  EXPECT_EQ(velocity->linear, gfx::Vector3dF(1, 2, 3));
  EXPECT_EQ(velocity->angular, gfx::Vector3dF(4, 5, 6));
}

TEST(XRVelocityTest, RelativeToStationaryBody) {
  const XRVelocity velocity{{1, 2, 3}, {4, 5, 6}};

  const XRVelocity relative = RelativeXRVelocity(
      {1, 1, 1}, velocity, {-2, 0, 5}, XRVelocity(), gfx::Transform());
  ExpectNear(relative.linear, velocity.linear);
  ExpectNear(relative.angular, velocity.angular);
}

TEST(XRVelocityTest, RelativeToRotatedBodyUsesItsCoordinates) {
  gfx::Transform body_from_mojo;
  body_from_mojo.RotateAboutYAxis(90);

  const XRVelocity relative =
      RelativeXRVelocity({0, 0, 0}, XRVelocity{{1, 0, 0}, {1, 0, 0}}, {0, 0, 0},
                         XRVelocity(), body_from_mojo);
  ExpectNear(relative.linear, gfx::Vector3dF(0, 0, -1));
  ExpectNear(relative.angular, gfx::Vector3dF(0, 0, -1));
}

TEST(XRVelocityTest, PointMovingWithTheBodyIsStillRelativeToIt) {
  const gfx::Point3F body_origin(0, 1, 0);
  const XRVelocity body_velocity{{1, 0, 0}, {0, 2, 0}};
  const gfx::Point3F point(0, 1, -1);

  const XRVelocity relative =
      RelativeXRVelocity(point, body_velocity.At(point, body_origin),
                         body_origin, body_velocity, gfx::Transform());
  ExpectNear(relative.linear, gfx::Vector3dF(0, 0, 0));
  ExpectNear(relative.angular, gfx::Vector3dF(0, 0, 0));
}

TEST(XRVelocityTest, StationaryPointRelativeToSpinningBody) {
  // Seen from a body spinning about y, a stationary point one meter in front
  // of it sweeps around the other way.
  const XRVelocity relative =
      RelativeXRVelocity({0, 0, -1}, XRVelocity(), {0, 0, 0},
                         XRVelocity{{0, 0, 0}, {0, 2, 0}}, gfx::Transform());
  ExpectNear(relative.linear, gfx::Vector3dF(2, 0, 0));
  ExpectNear(relative.angular, gfx::Vector3dF(0, -2, 0));
}

}  // namespace
}  // namespace blink
