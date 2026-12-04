// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_XR_XR_VELOCITY_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_XR_XR_VELOCITY_H_

#include <optional>

#include "device/vr/public/mojom/vr_service.mojom-blink-forward.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "ui/gfx/geometry/point3_f.h"
#include "ui/gfx/geometry/vector3d_f.h"

namespace gfx {
class Transform;
}  // namespace gfx

namespace blink {

// Velocities of a point moving with a rigid body.
struct MODULES_EXPORT XRVelocity {
  // Velocities of `point` when this point is at `origin`, both moving with the
  // same body.
  XRVelocity At(const gfx::Point3F& point, const gfx::Point3F& origin) const;

  // In meters per second.
  gfx::Vector3dF linear;
  // In radians per second about each axis.
  gfx::Vector3dF angular;
};

// Returns nullopt unless `velocity` has both velocities.
MODULES_EXPORT std::optional<XRVelocity> XRVelocityFromMojo(
    const device::mojom::blink::XRVelocity* velocity);

// Velocities of a point at `a` that moves with `a_velocity`, relative to a body
// whose point at `b` moves with `b_velocity`, in `b_space_from_mojo`'s
// coordinates. Positions and velocities are in mojo space.
MODULES_EXPORT XRVelocity
RelativeXRVelocity(const gfx::Point3F& a,
                   const XRVelocity& a_velocity,
                   const gfx::Point3F& b,
                   const XRVelocity& b_velocity,
                   const gfx::Transform& b_space_from_mojo);

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_XR_XR_VELOCITY_H_
