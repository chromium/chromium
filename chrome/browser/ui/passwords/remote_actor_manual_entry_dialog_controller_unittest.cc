// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/passwords/remote_actor_manual_entry_dialog_controller.h"

#include <optional>

#include "base/test/test_future.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace password_manager {

namespace {

class RemoteActorManualEntryDialogControllerTest
    : public ChromeRenderViewHostTestHarness {};

TEST_F(RemoteActorManualEntryDialogControllerTest,
       NullWebContentsFailsClosedAsynchronously) {
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  base::test::TestFuture<RemoteActorManualEntryDialogController::DialogOutcome>
      result;
  RemoteActorManualEntryDialogController controller(
      /*web_contents=*/nullptr, origin,
      /*default_save_to_gpm=*/true, result.GetCallback());
  EXPECT_EQ(controller.target_origin(), origin);
  EXPECT_EQ(controller.default_save_to_gpm(), true);

  controller.Show();
  EXPECT_FALSE(result.IsReady());
  ASSERT_FALSE(result.Get().has_value());
  EXPECT_EQ(result.Get().error(),
            RemoteActorManualEntryDialogDismissReason::kFailedToShow);
  EXPECT_EQ(controller.view_for_testing(), nullptr);
}

TEST_F(RemoteActorManualEntryDialogControllerTest,
       MissingModalDialogHostFailsClosedAsynchronously) {
  // Test WebContents from ChromeRenderViewHostTestHarness has no TabInterface /
  // TabDialogManager (similar to a dragged tab or non-tabbed WebContents);
  // Show() must fail closed without crashing.
  base::test::TestFuture<RemoteActorManualEntryDialogController::DialogOutcome>
      result;
  RemoteActorManualEntryDialogController controller(
      web_contents(), url::Origin::Create(GURL("https://example.com")),
      /*default_save_to_gpm=*/false, result.GetCallback());

  controller.Show();
  EXPECT_FALSE(result.IsReady());
  ASSERT_FALSE(result.Get().has_value());
  EXPECT_EQ(result.Get().error(),
            RemoteActorManualEntryDialogDismissReason::kFailedToShow);
  EXPECT_EQ(controller.view_for_testing(), nullptr);
}

TEST_F(RemoteActorManualEntryDialogControllerTest,
       DestructionWhilePendingCompletesWithCancelled) {
  base::test::TestFuture<RemoteActorManualEntryDialogController::DialogOutcome>
      result;
  {
    RemoteActorManualEntryDialogController controller(
        /*web_contents=*/nullptr,
        url::Origin::Create(GURL("https://example.com")),
        /*default_save_to_gpm=*/false, result.GetCallback());
    controller.Show();
  }
  EXPECT_TRUE(result.IsReady());
  ASSERT_FALSE(result.Get().has_value());
  EXPECT_EQ(result.Get().error(),
            RemoteActorManualEntryDialogDismissReason::kCancelled);
}

}  // namespace

}  // namespace password_manager
