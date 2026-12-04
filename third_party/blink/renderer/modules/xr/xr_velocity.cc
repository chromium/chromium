// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/xr/xr_velocity.h"

#include "device/vr/public/mojom/vr_service.mojom-blink.h"
#include "ui/gfx/geometry/transform.h"

namespace blink {

XRVelocity XRVelocity::At(const gfx::Point3F& point,
                          const gfx::Point3F& origin) const {
  return {linear + gfx::CrossProduct(angular, point - origin), angular};
}

std::optional<XRVelocity> XRVelocityFromMojo(
    const device::mojom::blink::XRVelocity* velocity) {
  if (!velocity || !velocity->linear || !velocity->angular) {
    return std::nullopt;
  }
  return XRVelocity{*velocity->linear, *velocity->angular};
}

XRVelocity RelativeXRVelocity(const gfx::Point3F& a,
                              const XRVelocity& a_velocity,
                              const gfx::Point3F& b,
                              const XRVelocity& b_velocity,
                              const gfx::Transform& b_space_from_mojo) {
  // The velocity of b's body at a.
  const XRVelocity b_velocity_at_a = b_velocity.At(a, b);
  return {
      b_space_from_mojo.MapVector(a_velocity.linear - b_velocity_at_a.linear),
      b_space_from_mojo.MapVector(a_velocity.angular - b_velocity.angular)};
}

}  // namespace blink
