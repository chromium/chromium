// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/test/pixel/ash_pixel_test_base.h"

namespace ash {

AshPixelTestBase::AshPixelTestBase() = default;

AshPixelTestBase::AshPixelTestBase(
    base::test::TaskEnvironment::TimeSource time_source)
    : AshTestBase(time_source) {}

AshPixelTestBase::~AshPixelTestBase() = default;

std::optional<pixel_test::InitParams>
AshPixelTestBase::CreatePixelTestInitParams() const {
  return GetParam();
}

}  // namespace ash
