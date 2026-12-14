// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/toolbar/cast/cast_toolbar_button_controller.h"

#include "base/values.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_profile.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

TEST(CastToolbarButtonControllerTest, IsActionShownByPolicy) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;

  EXPECT_FALSE(CastToolbarButtonController::IsActionShownByPolicy(&profile));

  profile.GetTestingPrefService()->SetUserPref(prefs::kShowCastIconInToolbar,
                                               base::Value(true));
  EXPECT_FALSE(CastToolbarButtonController::IsActionShownByPolicy(&profile));

  profile.GetTestingPrefService()->SetManagedPref(prefs::kShowCastIconInToolbar,
                                                  base::Value(false));
  EXPECT_FALSE(CastToolbarButtonController::IsActionShownByPolicy(&profile));

  profile.GetTestingPrefService()->SetManagedPref(prefs::kShowCastIconInToolbar,
                                                  base::Value(true));
  EXPECT_TRUE(CastToolbarButtonController::IsActionShownByPolicy(&profile));
}

}  // namespace
