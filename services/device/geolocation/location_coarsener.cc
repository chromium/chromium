// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/device/geolocation/location_coarsener.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "base/rand_util.h"
#include "base/time/time.h"
#include "services/device/public/mojom/geoposition.mojom.h"
#include "third_party/s2cellid/src/s2/s2cellid.h"
#include "third_party/s2cellid/src/s2/s2latlng.h"

namespace device {

namespace {

constexpr double kMinApproximateAccuracyMeters = 2000.0;
constexpr base::TimeDelta kOffsetUpdateInterval = base::Hours(1);

// Standard deviation in meters for the 2D Gaussian offset (quarter of the
// 2000m approximate accuracy scale, matching Android's LocationFudger).
constexpr double kOffsetStandardDeviationMeters =
    kMinApproximateAccuracyMeters / 4.0;

constexpr double kMetersPerDegreeLatitude = 111132.0;

double NextGaussian() {
  // Box-Muller transform using uniform random numbers in (0, 1].
  const double u1 = 1.0 - base::RandDouble();
  const double u2 = base::RandDouble();
  return std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * std::numbers::pi * u2);
}

double MetersToLatitudeDegrees(double meters) {
  return meters / kMetersPerDegreeLatitude;
}

double MetersToLongitudeDegrees(double meters, double latitude_degrees) {
  constexpr double kMaxLatitudeForLongitudeConversion = 89.9;
  const double clamped_lat =
      std::clamp(latitude_degrees, -kMaxLatitudeForLongitudeConversion,
                 kMaxLatitudeForLongitudeConversion);
  const double lat_radians = clamped_lat * std::numbers::pi / 180.0;
  return meters / (kMetersPerDegreeLatitude * std::cos(lat_radians));
}

}  // namespace

LocationCoarsener::LocationCoarsener()
    : offset_latitude_meters_(NextGaussian() * kOffsetStandardDeviationMeters),
      offset_longitude_meters_(NextGaussian() * kOffsetStandardDeviationMeters),
      last_offset_update_time_(base::TimeTicks::Now()) {}

LocationCoarsener::~LocationCoarsener() = default;

void LocationCoarsener::CoarsenPosition(mojom::Geoposition& position) {
  UpdateOffsetsIfNeeded();

  const double shifted_latitude =
      position.latitude + MetersToLatitudeDegrees(offset_latitude_meters_);
  const double shifted_longitude =
      position.longitude +
      MetersToLongitudeDegrees(offset_longitude_meters_, position.latitude);

  constexpr int kDefaultS2CellLevel = 11;
  const S2LatLng shifted_lat_lng =
      S2LatLng::FromDegrees(shifted_latitude, shifted_longitude).Normalized();
  const S2CellId coarse_cell =
      S2CellId(shifted_lat_lng).parent(kDefaultS2CellLevel);
  const S2LatLng coarse_center = coarse_cell.ToLatLng();

  position.latitude = coarse_center.lat().degrees();
  position.longitude = coarse_center.lng().degrees();
  // The actual uncertainty of the coarsened location is strictly larger
  // (roughly 2000m + position.accuracy) due to the combination of the original
  // hardware accuracy, the random Gaussian offset, and the S2 cell
  // quantization. However, Android's LocationFudger clamps to a floor of 2000
  // meters rather than adding them together, so we do the same here for
  // cross-platform parity. If the provider reported a lower accuracy (larger
  // radius), preserve the larger uncertainty.
  position.accuracy =
      std::max(position.accuracy, kMinApproximateAccuracyMeters);
  position.altitude = mojom::kBadAltitude;
  position.altitude_accuracy = mojom::kBadAccuracy;
  position.heading = mojom::kBadHeading;
  position.speed = mojom::kBadSpeed;
  position.is_precise = false;
}

void LocationCoarsener::SetOffsetMetersForTesting(double latitude_meters,
                                                  double longitude_meters) {
  offset_latitude_meters_ = latitude_meters;
  offset_longitude_meters_ = longitude_meters;
  last_offset_update_time_ = base::TimeTicks::Now();
}

void LocationCoarsener::UpdateOffsetsIfNeeded() {
  const base::TimeTicks now = base::TimeTicks::Now();
  if (now - last_offset_update_time_ >= kOffsetUpdateInterval) {
    // Weight of new Gaussian noise blended into the offset each hour.
    constexpr double kNewOffsetWeight = 0.03;
    // Equivalent to sqrt(1 - kNewOffsetWeight^2) to preserve variance.
    constexpr double kOldOffsetWeight = 0.9995498987;

    offset_latitude_meters_ =
        offset_latitude_meters_ * kOldOffsetWeight +
        NextGaussian() * kOffsetStandardDeviationMeters * kNewOffsetWeight;
    offset_longitude_meters_ =
        offset_longitude_meters_ * kOldOffsetWeight +
        NextGaussian() * kOffsetStandardDeviationMeters * kNewOffsetWeight;
    last_offset_update_time_ = now;
  }
}

}  // namespace device
