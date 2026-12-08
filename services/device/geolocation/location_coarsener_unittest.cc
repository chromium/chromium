// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/device/geolocation/location_coarsener.h"

#include <cmath>

#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "services/device/public/cpp/geolocation/geoposition.h"
#include "services/device/public/mojom/geoposition.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/s2cellid/src/s2/s2cellid.h"
#include "third_party/s2cellid/src/s2/s2latlng.h"

namespace device {
namespace {

constexpr double kMinApproximateAccuracyMeters = 2000.0;
constexpr int kDefaultS2CellLevel = 11;

mojom::Geoposition MakePrecisePosition(double latitude,
                                       double longitude,
                                       double accuracy) {
  mojom::Geoposition position;
  position.latitude = latitude;
  position.longitude = longitude;
  position.accuracy = accuracy;
  position.altitude = 42.5;
  position.altitude_accuracy = 5.0;
  position.heading = 180.0;
  position.speed = 3.5;
  position.timestamp = base::Time::Now();
  position.is_precise = true;
  return position;
}

TEST(LocationCoarsenerTest, CoarsensPositionAndStripsSensitiveFields) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  LocationCoarsener coarsener;
  coarsener.SetOffsetMetersForTesting(0.0, 0.0);

  constexpr double kRawLat = 37.4219999;
  constexpr double kRawLng = -122.0840575;
  mojom::Geoposition position = MakePrecisePosition(kRawLat, kRawLng, 15.0);

  coarsener.CoarsenPosition(position);

  EXPECT_TRUE(ValidateGeoposition(position));
  EXPECT_FALSE(position.is_precise);
  EXPECT_NE(position.latitude, kRawLat);
  EXPECT_NE(position.longitude, kRawLng);
  EXPECT_DOUBLE_EQ(position.accuracy, kMinApproximateAccuracyMeters);
  EXPECT_DOUBLE_EQ(position.altitude, mojom::kBadAltitude);
  EXPECT_DOUBLE_EQ(position.altitude_accuracy, mojom::kBadAccuracy);
  EXPECT_DOUBLE_EQ(position.heading, mojom::kBadHeading);
  EXPECT_DOUBLE_EQ(position.speed, mojom::kBadSpeed);

  // With zero offset, the coarsened position should match the exact center of
  // the Level 11 S2 cell containing (kRawLat, kRawLng).
  const S2LatLng expected_center =
      S2CellId(S2LatLng::FromDegrees(kRawLat, kRawLng))
          .parent(kDefaultS2CellLevel)
          .ToLatLng();
  EXPECT_DOUBLE_EQ(position.latitude, expected_center.lat().degrees());
  EXPECT_DOUBLE_EQ(position.longitude, expected_center.lng().degrees());
}

TEST(LocationCoarsenerTest, PreservesAccuracyLargerThanMinimumFloor) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  LocationCoarsener coarsener;
  // Any valid coordinates can be used here; latitude and longitude do not
  // affect accuracy floor preservation.
  constexpr double kArbitraryLatitude = 37.4219999;
  constexpr double kArbitraryLongitude = -122.0840575;
  mojom::Geoposition position =
      MakePrecisePosition(kArbitraryLatitude, kArbitraryLongitude, 3500.0);

  coarsener.CoarsenPosition(position);

  EXPECT_DOUBLE_EQ(position.accuracy, 3500.0);
  EXPECT_FALSE(position.is_precise);
}

TEST(LocationCoarsenerTest, TemporalStabilityWithinOneHourWindow) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  LocationCoarsener coarsener;

  constexpr double kRawLat = 37.4219999;
  constexpr double kRawLng = -122.0840575;
  mojom::Geoposition first = MakePrecisePosition(kRawLat, kRawLng, 20.0);
  coarsener.CoarsenPosition(first);
  const double initial_lat_offset =
      coarsener.offset_latitude_meters_for_testing();
  const double initial_lng_offset =
      coarsener.offset_longitude_meters_for_testing();

  // Repeated queries within 1 hour must use the exact same offset and return
  // identical coarsened coordinates.
  for (int i = 0; i < 10; ++i) {
    task_environment.FastForwardBy(base::Minutes(5));
    mojom::Geoposition subsequent = MakePrecisePosition(kRawLat, kRawLng, 20.0);
    coarsener.CoarsenPosition(subsequent);
    EXPECT_DOUBLE_EQ(subsequent.latitude, first.latitude);
    EXPECT_DOUBLE_EQ(subsequent.longitude, first.longitude);
    EXPECT_DOUBLE_EQ(coarsener.offset_latitude_meters_for_testing(),
                     initial_lat_offset);
    EXPECT_DOUBLE_EQ(coarsener.offset_longitude_meters_for_testing(),
                     initial_lng_offset);
  }

  // Advancing past the 1-hour interval updates the drifting offset slowly.
  task_environment.FastForwardBy(base::Minutes(15));
  mojom::Geoposition after_hour = MakePrecisePosition(kRawLat, kRawLng, 20.0);
  coarsener.CoarsenPosition(after_hour);
  EXPECT_NE(coarsener.offset_latitude_meters_for_testing(), initial_lat_offset);
  EXPECT_NE(coarsener.offset_longitude_meters_for_testing(),
            initial_lng_offset);
}

TEST(LocationCoarsenerTest, HandlesPolarAndAntimeridianCoordinates) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  LocationCoarsener coarsener;
  coarsener.SetOffsetMetersForTesting(1500.0, 1500.0);

  mojom::Geoposition near_pole = MakePrecisePosition(89.99, 179.99, 10.0);
  coarsener.CoarsenPosition(near_pole);
  EXPECT_TRUE(ValidateGeoposition(near_pole));
  EXPECT_FALSE(near_pole.is_precise);

  mojom::Geoposition south_antimeridian =
      MakePrecisePosition(-89.99, -179.99, 10.0);
  coarsener.CoarsenPosition(south_antimeridian);
  EXPECT_TRUE(ValidateGeoposition(south_antimeridian));
  EXPECT_FALSE(south_antimeridian.is_precise);
}

TEST(LocationCoarsenerTest, ZeroAndSmallAccuracyClampedToMinimumFloor) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  LocationCoarsener coarsener;
  for (double input_accuracy : {0.0, 5.0, 15.0, 100.0, 1999.9}) {
    mojom::Geoposition position =
        MakePrecisePosition(37.4219999, -122.0840575, input_accuracy);
    coarsener.CoarsenPosition(position);
    EXPECT_DOUBLE_EQ(position.accuracy, kMinApproximateAccuracyMeters);
    EXPECT_FALSE(position.is_precise);
  }
}

TEST(LocationCoarsenerTest, MultipleHourDriftAndPreservedVariance) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  LocationCoarsener coarsener;

  mojom::Geoposition initial =
      MakePrecisePosition(37.4219999, -122.0840575, 10.0);
  coarsener.CoarsenPosition(initial);
  double prev_lat_offset = coarsener.offset_latitude_meters_for_testing();
  double prev_lng_offset = coarsener.offset_longitude_meters_for_testing();

  for (int hour = 1; hour <= 5; ++hour) {
    task_environment.FastForwardBy(base::Hours(1));
    mojom::Geoposition next_pos =
        MakePrecisePosition(37.4219999, -122.0840575, 10.0);
    coarsener.CoarsenPosition(next_pos);

    const double curr_lat_offset =
        coarsener.offset_latitude_meters_for_testing();
    const double curr_lng_offset =
        coarsener.offset_longitude_meters_for_testing();

    EXPECT_NE(curr_lat_offset, prev_lat_offset);
    EXPECT_NE(curr_lng_offset, prev_lng_offset);

    EXPECT_LT(std::abs(curr_lat_offset), 3500.0);
    EXPECT_LT(std::abs(curr_lng_offset), 3500.0);

    prev_lat_offset = curr_lat_offset;
    prev_lng_offset = curr_lng_offset;
  }
}

TEST(LocationCoarsenerTest, EquatorAndPrimeMeridian) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  LocationCoarsener coarsener;
  coarsener.SetOffsetMetersForTesting(0.0, 0.0);

  mojom::Geoposition position = MakePrecisePosition(0.0, 0.0, 10.0);
  coarsener.CoarsenPosition(position);

  EXPECT_TRUE(ValidateGeoposition(position));
  EXPECT_FALSE(position.is_precise);
  EXPECT_DOUBLE_EQ(position.accuracy, kMinApproximateAccuracyMeters);

  const S2LatLng expected_center = S2CellId(S2LatLng::FromDegrees(0.0, 0.0))
                                       .parent(kDefaultS2CellLevel)
                                       .ToLatLng();
  EXPECT_DOUBLE_EQ(position.latitude, expected_center.lat().degrees());
  EXPECT_DOUBLE_EQ(position.longitude, expected_center.lng().degrees());
}

TEST(LocationCoarsenerTest, SetOffsetMetersForTestingReproducibility) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  LocationCoarsener coarsener1;
  LocationCoarsener coarsener2;
  coarsener1.SetOffsetMetersForTesting(250.0, -400.0);
  coarsener2.SetOffsetMetersForTesting(250.0, -400.0);

  mojom::Geoposition pos1 = MakePrecisePosition(48.8584, 2.2945, 5.0);
  mojom::Geoposition pos2 = MakePrecisePosition(48.8584, 2.2945, 5.0);

  coarsener1.CoarsenPosition(pos1);
  coarsener2.CoarsenPosition(pos2);

  EXPECT_DOUBLE_EQ(pos1.latitude, pos2.latitude);
  EXPECT_DOUBLE_EQ(pos1.longitude, pos2.longitude);
  EXPECT_DOUBLE_EQ(pos1.accuracy, pos2.accuracy);
}

}  // namespace
}  // namespace device
