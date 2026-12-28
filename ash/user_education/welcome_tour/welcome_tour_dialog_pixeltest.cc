// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/constants/ash_features.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_base.h"
#include "ash/test/pixel/ash_pixel_test_variant_builder.h"
#include "ash/user_education/user_education_ash_test_base.h"
#include "ash/user_education/welcome_tour/welcome_tour_dialog.h"
#include "base/test/scoped_feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {

class WelcomeTourDialogPixelTest
    : public AshPixelTestBaseT<UserEducationAshTestBase> {
 private:
  // UserEducationAshTestBase:
  void SetUp() override {
    scoped_feature_list_.InitAndEnableFeature(
        features::kWelcomeTourForceUserEligibility);
    UserEducationAshTestBase::SetUp();
    SimulateUserLogin(AccountId::FromUserEmail("primary@test"));
  }

  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_ASH_PIXEL_TEST_SUITE_P(
    WelcomeTourDialogPixelTest,
    pixel_test::VariantBuilder().WithSystemBlur().Build());

TEST_P(WelcomeTourDialogPixelTest, Appearance) {
  ASSERT_TRUE(WelcomeTourDialog::Get());

  // Take a screenshot of the Welcome Tour dialog.
  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "welcome_tour_dialog", /*revision_number=*/0, WelcomeTourDialog::Get()));
}

}  // namespace ash
