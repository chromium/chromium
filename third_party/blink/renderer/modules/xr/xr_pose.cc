// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/xr/xr_pose.h"

#include "third_party/blink/renderer/core/geometry/dom_point_read_only.h"
#include "third_party/blink/renderer/modules/xr/xr_rigid_transform.h"

namespace blink {

XRPose::XRPose(const gfx::Transform& pose_model_matrix,
               bool emulated_position,
               const std::optional<XRVelocity>& velocity)
    : transform_(MakeGarbageCollected<XRRigidTransform>(pose_model_matrix)),
      emulated_position_(emulated_position) {
  if (velocity) {
    linear_velocity_ = DOMPointReadOnly::Create(
        velocity->linear.x(), velocity->linear.y(), velocity->linear.z(), 0);
    angular_velocity_ = DOMPointReadOnly::Create(
        velocity->angular.x(), velocity->angular.y(), velocity->angular.z(), 0);
  }
}

void XRPose::Trace(Visitor* visitor) const {
  visitor->Trace(transform_);
  visitor->Trace(linear_velocity_);
  visitor->Trace(angular_velocity_);
  ScriptWrappable::Trace(visitor);
}

}  // namespace blink
