// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/dialogs/ui_bundled/java_script_dialog_blocking_state.h"

#import "ios/chrome/browser/dialogs/ui_bundled/java_script_blocking_fake_web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/page_transition_types.h"

// Test fixture for testing JavaScriptDialogBlockingState.
class JavaScriptDialogBlockingStateTest : public PlatformTest {
 protected:
  JavaScriptDialogBlockingStateTest() : PlatformTest() {
    JavaScriptDialogBlockingState::CreateForWebState(&web_state_);
  }

  JavaScriptDialogBlockingState& state() {
    return *JavaScriptDialogBlockingState::FromWebState(&web_state_);
  }
  JavaScriptBlockingFakeWebState& web_state() { return web_state_; }

 private:
  JavaScriptBlockingFakeWebState web_state_;
};

// Tests that show_blocking_option() returns true after the first call to
// JavaScriptDialogWasShown() for a given presenter.
TEST_F(JavaScriptDialogBlockingStateTest, ShouldShow) {
  EXPECT_FALSE(state().show_blocking_option());
  state().JavaScriptDialogWasShown();
  EXPECT_TRUE(state().show_blocking_option());
}

// Tests that blocked() returns true after a call
// to JavaScriptDialogBlockingOptionSelected() for a given presenter.
TEST_F(JavaScriptDialogBlockingStateTest, BlockingOptionSelected) {
  EXPECT_FALSE(state().blocked());
  state().JavaScriptDialogBlockingOptionSelected();
  EXPECT_TRUE(state().blocked());
}

// Tests that state is reset after committed user-initiated navigations.
TEST_F(JavaScriptDialogBlockingStateTest, StopBlockingForUserInitiated) {
  // Verify that state is reset after a committed document-changing,
  // user-initiated navigation.
  state().JavaScriptDialogWasShown();
  state().JavaScriptDialogBlockingOptionSelected();
  EXPECT_TRUE(state().show_blocking_option());
  EXPECT_TRUE(state().blocked());
  web_state().SimulateCommittedNavigation(
      /*renderer_initiated=*/false, /*same_document=*/false,
      ui::PAGE_TRANSITION_TYPED, /*change_last_committed_item=*/true);
  EXPECT_FALSE(state().show_blocking_option());
  EXPECT_FALSE(state().blocked());

  // Verify that state is reset after a committed same-document,
  // user-initiated navigation.
  state().JavaScriptDialogWasShown();
  state().JavaScriptDialogBlockingOptionSelected();
  EXPECT_TRUE(state().show_blocking_option());
  EXPECT_TRUE(state().blocked());
  web_state().SimulateCommittedNavigation(
      /*renderer_initiated=*/false, /*same_document=*/true,
      ui::PAGE_TRANSITION_LINK, /*change_last_committed_item=*/true);
  EXPECT_FALSE(state().show_blocking_option());
  EXPECT_FALSE(state().blocked());
}

// Tests that state is reset after committed document-changing navigations.
TEST_F(JavaScriptDialogBlockingStateTest, StopBlockingForDocumentChange) {
  // Verify that state is reset after a committed document-changing,
  // renderer-initiated navigation.
  state().JavaScriptDialogWasShown();
  state().JavaScriptDialogBlockingOptionSelected();
  EXPECT_TRUE(state().show_blocking_option());
  EXPECT_TRUE(state().blocked());
  web_state().SimulateCommittedNavigation(
      /*renderer_initiated=*/true, /*same_document=*/false,
      ui::PAGE_TRANSITION_LINK, /*change_last_committed_item=*/true);
  EXPECT_FALSE(state().show_blocking_option());
  EXPECT_FALSE(state().blocked());
}

// Tests that state continues to return true after a committed reload.
TEST_F(JavaScriptDialogBlockingStateTest, ContinueBlockingForReload) {
  state().JavaScriptDialogWasShown();
  state().JavaScriptDialogBlockingOptionSelected();
  EXPECT_TRUE(state().show_blocking_option());
  EXPECT_TRUE(state().blocked());
  web_state().SimulateCommittedNavigation(
      /*renderer_initiated=*/true, /*same_document=*/false,
      ui::PAGE_TRANSITION_RELOAD, /*change_last_committed_item=*/true);
  EXPECT_TRUE(state().show_blocking_option());
  EXPECT_TRUE(state().blocked());
}

// Tests that state returns true after a committed renderer-initiated,
// same-document navigation.
TEST_F(JavaScriptDialogBlockingStateTest,
       ContinueBlockingForRendererInitiatedSameDocument) {
  state().JavaScriptDialogWasShown();
  state().JavaScriptDialogBlockingOptionSelected();
  EXPECT_TRUE(state().show_blocking_option());
  EXPECT_TRUE(state().blocked());
  web_state().SimulateCommittedNavigation(
      /*renderer_initiated=*/true, /*same_document=*/true,
      ui::PAGE_TRANSITION_LINK, /*change_last_committed_item=*/false);
  EXPECT_TRUE(state().show_blocking_option());
  EXPECT_TRUE(state().blocked());
}

// Tests that state is preserved when a navigation finishes without committing
// (such as an aborted provisional load or HTTP 204 response).
TEST_F(JavaScriptDialogBlockingStateTest,
       ContinueBlockingForUncommittedNavigation) {
  // Uncommitted renderer-initiated navigation preserves show_blocking_option().
  state().JavaScriptDialogWasShown();
  EXPECT_TRUE(state().show_blocking_option());
  web_state().SimulateUncommittedNavigation(/*renderer_initiated=*/true,
                                            /*same_document=*/false,
                                            ui::PAGE_TRANSITION_LINK);
  EXPECT_TRUE(state().show_blocking_option());

  // Uncommitted renderer-initiated and user-initiated navigations preserve
  // blocked() and show_blocking_option().
  state().JavaScriptDialogBlockingOptionSelected();
  EXPECT_TRUE(state().blocked());
  web_state().SimulateUncommittedNavigation(/*renderer_initiated=*/true,
                                            /*same_document=*/false,
                                            ui::PAGE_TRANSITION_LINK);
  EXPECT_TRUE(state().show_blocking_option());
  EXPECT_TRUE(state().blocked());

  web_state().SimulateUncommittedNavigation(/*renderer_initiated=*/false,
                                            /*same_document=*/false,
                                            ui::PAGE_TRANSITION_TYPED);
  EXPECT_TRUE(state().show_blocking_option());
  EXPECT_TRUE(state().blocked());

  // A subsequent committed document-changing navigation resets the state.
  web_state().SimulateCommittedNavigation(
      /*renderer_initiated=*/true, /*same_document=*/false,
      ui::PAGE_TRANSITION_LINK, /*change_last_committed_item=*/true);
  EXPECT_FALSE(state().show_blocking_option());
  EXPECT_FALSE(state().blocked());
}
