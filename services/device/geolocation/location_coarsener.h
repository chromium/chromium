// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_DEVICE_GEOLOCATION_LOCATION_COARSENER_H_
#define SERVICES_DEVICE_GEOLOCATION_LOCATION_COARSENER_H_

#include "base/time/time.h"
#include "services/device/public/mojom/geoposition.mojom-forward.h"

namespace device {

// Coarsens precise `mojom::Geoposition` fixes into approximate positions when
// a client only has approximate geolocation permission.
//
// Coarsening combines:
// 1. A slowly drifting 2D Gaussian random offset (updated at most once per
//    hour with 3% new Gaussian noise) to prevent averaging attacks across
//    repeated calls and avoid sharp S2 cell boundary transitions.
// 2. Snapping the shifted coordinates to the center of the parent S2 cell at
//    Level 11 (~4 km edge length).
// 3. Enforcing a minimum accuracy floor (2000 meters) and stripping secondary
//    telemetry fields (`altitude`, `altitude_accuracy`, `heading`, `speed`).
class LocationCoarsener {
 public:
  LocationCoarsener();
  LocationCoarsener(const LocationCoarsener&) = delete;
  LocationCoarsener& operator=(const LocationCoarsener&) = delete;
  ~LocationCoarsener();

  // Coarsens `position` in place and marks `position.is_precise = false`.
  void CoarsenPosition(mojom::Geoposition& position);

  void SetOffsetMetersForTesting(double latitude_meters,
                                 double longitude_meters);
  double offset_latitude_meters_for_testing() const {
    return offset_latitude_meters_;
  }
  double offset_longitude_meters_for_testing() const {
    return offset_longitude_meters_;
  }

 private:
  void UpdateOffsetsIfNeeded();

  double offset_latitude_meters_;
  double offset_longitude_meters_;
  base::TimeTicks last_offset_update_time_;
};

}  // namespace device

#endif  // SERVICES_DEVICE_GEOLOCATION_LOCATION_COARSENER_H_
