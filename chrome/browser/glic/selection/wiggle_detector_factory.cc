// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/selection/wiggle_detector_factory.h"

#include <cstddef>
#include <iterator>
#include <memory>

#include "base/containers/span.h"
#include "base/notreached.h"
#include "chrome/browser/glic/selection/legacy_shake_detector.h"
#include "chrome/browser/glic/selection/wiggle_detector_impl.h"

namespace glic {

base::span<const WiggleDetectorType> GetAvailableWiggleDetectorTypes() {
  static constexpr WiggleDetectorType kTypes[] = {
      WiggleDetectorType::kLevel0, WiggleDetectorType::kLevel1,
      WiggleDetectorType::kLevel2, WiggleDetectorType::kLevel3,
      WiggleDetectorType::kLegacyShake};
  static_assert(std::size(kTypes) ==
                static_cast<size_t>(WiggleDetectorType::kMaxValue) + 1);
  return kTypes;
}

std::unique_ptr<WiggleDetector> CreateWiggleDetector(WiggleDetectorType type) {
  using Sensitivity = WiggleDetectorImpl::Sensitivity;
  switch (type) {
    case WiggleDetectorType::kLevel0:
      return std::make_unique<WiggleDetectorImpl>(Sensitivity::kLevel0);
    case WiggleDetectorType::kLevel1:
      return std::make_unique<WiggleDetectorImpl>(Sensitivity::kLevel1);
    case WiggleDetectorType::kLevel2:
      return std::make_unique<WiggleDetectorImpl>(Sensitivity::kLevel2);
    case WiggleDetectorType::kLevel3:
      return std::make_unique<WiggleDetectorImpl>(Sensitivity::kLevel3);
    case WiggleDetectorType::kLegacyShake:
      return std::make_unique<LegacyShakeDetector>();
  }
  NOTREACHED();
}

}  // namespace glic
