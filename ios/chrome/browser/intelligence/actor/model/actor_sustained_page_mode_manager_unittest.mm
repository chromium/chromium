// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_sustained_page_mode_manager.h"

#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace actor {

namespace {

class ActorSustainedPageModeManagerTest : public PlatformTest {
 protected:
  ActorSustainedPageModeManager manager_;
};

// Tests that the manager starts in the foreground and tracks background and
// foreground transitions.
TEST_F(ActorSustainedPageModeManagerTest,
       TracksProfileBackgroundAndForegroundTransitions) {
  EXPECT_FALSE(manager_.is_profile_in_background());

  manager_.OnProfileEnteredBackground();
  EXPECT_TRUE(manager_.is_profile_in_background());

  manager_.OnProfileEnteredForeground();
  EXPECT_FALSE(manager_.is_profile_in_background());

  manager_.OnProfileEnteredBackground();
  EXPECT_TRUE(manager_.is_profile_in_background());
}

}  // namespace

}  // namespace actor
