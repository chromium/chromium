// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/find_in_page/model/find_in_page_util.h"

#import "ios/chrome/browser/find_in_page/model/find_tab_helper.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

class FindInPageUtilTest : public PlatformTest {
 protected:
  web::WebTaskEnvironment task_environment_;
};

// Tests that `IsFindNavigatorVisibleInTab` returns false for a null `WebState`.
TEST_F(FindInPageUtilTest, ReturnsFalseForNullTab) {
  EXPECT_FALSE(IsFindNavigatorVisibleInTab(nullptr));
}

// Tests that `IsFindNavigatorVisibleInTab` returns false when no
// `FindTabHelper` is attached to the `WebState`.
TEST_F(FindInPageUtilTest, ReturnsFalseWithoutFindTabHelper) {
  web::FakeWebState web_state;
  EXPECT_FALSE(IsFindNavigatorVisibleInTab(&web_state));
}

// Tests that `IsFindNavigatorVisibleInTab` reflects `FindTabHelper`'s active
// state.
TEST_F(FindInPageUtilTest, ReflectsFindTabHelperActiveState) {
  web::FakeWebState web_state;
  FindTabHelper::CreateForWebState(&web_state);
  FindTabHelper* find_tab_helper = FindTabHelper::FromWebState(&web_state);
  id mock_fullscreen_handler = OCMProtocolMock(@protocol(FullscreenCommands));
  find_tab_helper->SetFullscreenHandler(mock_fullscreen_handler);

  EXPECT_FALSE(IsFindNavigatorVisibleInTab(&web_state));

  find_tab_helper->SetFindUIActive(true);
  EXPECT_TRUE(IsFindNavigatorVisibleInTab(&web_state));

  find_tab_helper->SetFindUIActive(false);
  EXPECT_FALSE(IsFindNavigatorVisibleInTab(&web_state));
}
