// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/accessibility/caption_bubble_context_views.h"

#include <string>

#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"

namespace captions {
namespace {

using CaptionBubbleContextViewsTest = ChromeRenderViewHostTestHarness;

TEST_F(CaptionBubbleContextViewsTest, MethodsSafeAfterWebContentsDestroyed) {
  CaptionBubbleContextViews context(web_contents());
  const std::string expected_session_id =
      web_contents()->GetBrowserContext()->UniqueId();
  EXPECT_EQ(expected_session_id, context.GetSessionId());

  DeleteContents();

  EXPECT_EQ(expected_session_id, context.GetSessionId());
  EXPECT_FALSE(context.ShouldAvoidOverlap());

  bool bounds_callback_called = false;
  context.GetBounds(
      base::BindLambdaForTesting([&bounds_callback_called](const gfx::Rect&) {
        bounds_callback_called = true;
      }));
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(bounds_callback_called);

  context.Activate();
  context.GetOpenCaptionSettingsCallback().Run();
}

}  // namespace
}  // namespace captions
