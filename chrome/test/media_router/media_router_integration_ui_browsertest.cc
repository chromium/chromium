// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/files/file_path.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/ui/media_router/media_router_ui_helper.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/media_router/media_router_integration_browsertest.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

namespace media_router {

class MediaRouterIntegrationCastUiBrowserTest
    : public MediaRouterIntegrationBrowserTest {
 public:
  MediaRouterIntegrationCastUiBrowserTest()
      : MediaRouterIntegrationBrowserTest(UiForBrowserTest::kCast) {}
  ~MediaRouterIntegrationCastUiBrowserTest() override = default;
};

#if BUILDFLAG(IS_CHROMEOS)
// TODO(crbug.com/380369297): Test fixture is not compatible with ChromeOS.
#define MAYBE_MirrorHtml5VideoFullscreen DISABLED_MirrorHtml5VideoFullscreen
#else
#define MAYBE_MirrorHtml5VideoFullscreen MirrorHtml5VideoFullscreen
#endif
IN_PROC_BROWSER_TEST_F(MediaRouterIntegrationCastUiBrowserTest,
                       MAYBE_MirrorHtml5VideoFullscreen) {
  OpenTestPage(FILE_PATH_LITERAL("basic_test.html"));
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(web_contents);

  test_ui_->ShowDialog();
  test_ui_->WaitForSinkAvailable(receiver_);
  test_ui_->StartCasting(receiver_);
  test_ui_->WaitForAnyRoute();
  ASSERT_FALSE(test_ui_->GetRouteIdForSink(receiver_).empty());

  ExecuteJavaScriptAPI(web_contents, "playVideo();");

  // Ensure the dialog is closed and the page is focused so requestFullscreen()
  // receives transient user activation.
  if (test_ui_->IsDialogShown()) {
    test_ui_->HideDialog();
  }
  web_contents->Focus();

  // Enter and exit fullscreen on the playing video, then verify the Cast route
  // is still live and can be stopped through the Cast dialog.
  {
    ui_test_utils::FullscreenWaiter fullscreen_waiter(browser(),
                                                      {.tab_fullscreen = true});
    ASSERT_TRUE(content::ExecJs(
        web_contents, "document.getElementById('video').requestFullscreen();"));
    fullscreen_waiter.Wait();
  }
  {
    ui_test_utils::FullscreenWaiter fullscreen_waiter(
        browser(), {.tab_fullscreen = false});
    ASSERT_TRUE(content::ExecJs(web_contents, "document.exitFullscreen();"));
    fullscreen_waiter.Wait();
  }

  if (!test_ui_->IsDialogShown()) {
    test_ui_->ShowDialog();
  }
  test_ui_->WaitForSink(receiver_);
  EXPECT_FALSE(test_ui_->GetRouteIdForSink(receiver_).empty());
  test_ui_->StopCasting(receiver_);
  WaitUntilNoRoutes(web_contents);
  test_ui_->HideDialog();
}

IN_PROC_BROWSER_TEST_F(MediaRouterIntegrationBrowserTest, MANUAL_Dialog_Basic) {
  OpenTestPage(FILE_PATH_LITERAL("basic_test.html"));

  // The video needs to be playing before the GMC button will show up.
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(web_contents);
  ExecuteJavaScriptAPI(web_contents, "playVideo();");

  test_ui_->ShowDialog();
  test_ui_->WaitForSinkAvailable(receiver_);

  // This is expected to close the dialog.
  test_ui_->StartCasting(receiver_);
  test_ui_->WaitForAnyRoute();

  EXPECT_FALSE(test_ui_->IsDialogShown());
  test_ui_->ShowDialog();
  test_ui_->WaitForSinkAvailable(receiver_);
}

}  // namespace media_router
