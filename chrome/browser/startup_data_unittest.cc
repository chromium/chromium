// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/startup_data.h"

#include "testing/gtest/include/gtest/gtest.h"

namespace {

// Tests that `StartupData::actual_locale()` starts empty and updates via
// `set_actual_locale()`.
TEST(StartupDataTest, ActualLocaleDefaultsEmptyAndUpdates) {
  StartupData startup_data;
  EXPECT_TRUE(startup_data.actual_locale().empty());

  startup_data.set_actual_locale("en-GB");
  EXPECT_EQ("en-GB", startup_data.actual_locale());

  startup_data.set_actual_locale("fr-FR");
  EXPECT_EQ("fr-FR", startup_data.actual_locale());
}

}  // namespace
