// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cmath>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <string_view>

#include "base/base_paths.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/notreached.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/glic/selection/wiggle_detector_impl.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/point_f.h"

namespace glic {
namespace {

// Both sides do the same float operations, so the angles match up to the 5
// decimals stored in the golden. Other platforms' `exp` and `atan2` may round
// differently, by an ulp (6e-5 degrees near the thresholds). Doing the math in
// double instead was off by up to 1e-3 degrees, so this still catches that.
constexpr float kAngleToleranceDegrees = 5e-4f;

std::optional<base::DictValue> ReadGolden() {
  base::FilePath path;
  if (!base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &path)) {
    ADD_FAILURE() << "Failed to resolve DIR_SRC_TEST_DATA_ROOT";
    return std::nullopt;
  }
  path = path.AppendASCII(
      "chrome/browser/glic/selection/test/data/wiggle_golden.json");
  std::string contents;
  if (!base::ReadFileToString(path, &contents)) {
    ADD_FAILURE() << "Failed to read " << path;
    return std::nullopt;
  }
  std::optional<base::DictValue> golden =
      base::JSONReader::ReadDict(contents, base::JSON_PARSE_RFC);
  if (!golden) {
    ADD_FAILURE() << "Failed to parse JSON in " << path;
  }
  return golden;
}

WiggleDetectorImpl::Sensitivity ToSensitivity(int level) {
  switch (level) {
    case 0:
      return WiggleDetectorImpl::Sensitivity::kLevel0;
    case 1:
      return WiggleDetectorImpl::Sensitivity::kLevel1;
    case 2:
      return WiggleDetectorImpl::Sensitivity::kLevel2;
    case 3:
      return WiggleDetectorImpl::Sensitivity::kLevel3;
    default:
      NOTREACHED();
  }
}

// Replays test/data/wiggle_golden.json: outputs of the Android detector this
// is ported from, on synthetic mouse paths. See test/data/wiggle_golden.md for
// how it was made.
TEST(WiggleDetectorImplGoldenTest, MatchesAndroidDetector) {
  std::optional<base::DictValue> golden = ReadGolden();
  ASSERT_TRUE(golden);
  const base::ListValue* cases = golden->FindList("cases");
  ASSERT_TRUE(cases);
  ASSERT_FALSE(cases->empty());

  for (const base::Value& case_value : *cases) {
    const base::DictValue& test_case = case_value.GetDict();
    std::optional<std::string_view> name = test_case.FindStr("name");
    const base::ListValue* samples = test_case.FindList("samples");
    const base::ListValue* levels = test_case.FindList("levels");
    ASSERT_TRUE(name && samples && levels);
    ASSERT_EQ(levels->size(), 4u) << *name;

    for (const base::Value& level_value : *levels) {
      const base::DictValue& level = level_value.GetDict();
      std::optional<int> level_number = level.FindInt("level");
      ASSERT_TRUE(level_number.has_value()) << *name;
      SCOPED_TRACE(base::StrCat(
          {*name, ", level ", base::NumberToString(*level_number)}));
      const base::ListValue* angles = level.FindList("angles");
      const base::ListValue* fired = level.FindList("fired");
      ASSERT_TRUE(angles && fired);
      ASSERT_EQ(angles->size(), samples->size());
      std::set<size_t> expected_fired;
      for (const base::Value& index : *fired) {
        expected_fired.insert(index.GetInt());
      }

      WiggleDetectorImpl detector(ToSensitivity(*level_number));
      for (size_t i = 0; i < samples->size(); ++i) {
        const base::ListValue& sample = (*samples)[i].GetList();
        gfx::PointF position(static_cast<float>(sample[1].GetDouble()),
                             static_cast<float>(sample[2].GetDouble()));
        base::TimeTicks time =
            base::TimeTicks() + base::Milliseconds(sample[0].GetInt());
        bool did_fire = detector.AddSample(position, time);

        auto expected_angle = static_cast<float>((*angles)[i].GetDouble());
        if (did_fire != expected_fired.contains(i) ||
            !(std::abs(detector.accumulated_degrees_for_testing() -
                       expected_angle) <= kAngleToleranceDegrees)) {
          ADD_FAILURE() << "First mismatch at sample " << i << ": fired "
                        << did_fire << ", angle "
                        << detector.accumulated_degrees_for_testing()
                        << "; expected fired " << expected_fired.contains(i)
                        << ", angle " << expected_angle;
          break;
        }
      }
    }
  }
}

}  // namespace

}  // namespace glic
