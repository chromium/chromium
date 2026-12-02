// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/password_change/detached_web_contents.h"

#include <memory>
#include <string_view>
#include <utility>

#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/password_manager/password_change/features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/file_system_chooser_test_helpers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace {

class DetachedWebContentsBrowserTest : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
  }
};

// Regression test for crbug.com/438702587: a `WebContents` that isn't attached
// to a widget never produces frames, so `requestAnimationFrame()` callbacks
// never run and sites waiting on them stall. `DetachedWebContents` must keep
// frames flowing even though it is never shown to the user.
IN_PROC_BROWSER_TEST_F(DetachedWebContentsBrowserTest,
                       RequestAnimationFrameRuns) {
#if BUILDFLAG(IS_OZONE)
  if (ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP()
        << "Headless pages don't render on Wayland (crbug.com/584774816).";
  }
#endif
  DetachedWebContents detached_web_contents(
      GetProfile(), embedded_test_server()->GetURL("/title1.html"));
  content::WebContents* web_contents = detached_web_contents.GetWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(web_contents));

  // Waits for several consecutive animation frames, so a single stray frame is
  // not enough to pass. Resolves with "timeout" if frames don't arrive in time,
  // so a regression fails cleanly instead of hanging until the test times out.
  static constexpr char kWaitForAnimationFramesScript[] = R"(
    new Promise(resolve => {
      let framesLeft = 3;
      const onFrame = () => {
        if (--framesLeft === 0) {
          resolve('raf');
          return;
        }
        requestAnimationFrame(onFrame);
      };
      requestAnimationFrame(onFrame);
      setTimeout(() => resolve('timeout'), $1);
    })
  )";

  const double timeout_ms = TestTimeouts::action_timeout().InMillisecondsF();
  EXPECT_EQ("raf",
            content::EvalJs(
                web_contents,
                content::JsReplace(kWaitForAnimationFramesScript, timeout_ms)));
}

// Regression test: `DetachedWebContents` is hosted in a never-shown widget and
// must report `Visibility::HIDDEN` so File System Access pickers cannot be
// opened from the invisible page even with transient user activation.
IN_PROC_BROWSER_TEST_F(DetachedWebContentsBrowserTest, BlocksFilePickers) {
  DetachedWebContents detached_web_contents(
      GetProfile(), embedded_test_server()->GetURL("/title1.html"));
  content::WebContents* web_contents = detached_web_contents.GetWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(web_contents));

  EXPECT_EQ(web_contents->GetVisibility(), content::Visibility::HIDDEN);

  for (std::string_view picker_method :
       {"showOpenFilePicker", "showSaveFilePicker", "showDirectoryPicker"}) {
    SCOPED_TRACE(picker_method);
    content::SelectFileDialogParams dialog_params;
    {
      ui::ScopedSetSelectFileDialogFactory scoped_factory(
          std::make_unique<content::CancellingSelectFileDialogFactory>(
              &dialog_params));
      EXPECT_EQ("AbortError",
                content::EvalJs(
                    web_contents,
                    base::StrCat({"window.", picker_method,
                                  "().then(() => 'opened', e => e.name)"})));
    }
    EXPECT_EQ(dialog_params.type, ui::SelectFileDialog::SELECT_NONE);
  }
}

IN_PROC_BROWSER_TEST_F(DetachedWebContentsBrowserTest,
                       BecomesVisibleWhenReleasedToTabStrip) {
  auto detached_web_contents = std::make_unique<DetachedWebContents>(
      GetProfile(), embedded_test_server()->GetURL("/title1.html"));
  content::WebContents* web_contents = detached_web_contents->GetWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(web_contents));
  EXPECT_EQ(web_contents->GetVisibility(), content::Visibility::HIDDEN);

  browser()->GetTabStripModel()->AppendWebContents(
      DetachedWebContents::ReleaseWebContents(std::move(detached_web_contents)),
      /*foreground=*/true);
  EXPECT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);
}

class DetachedWebContentsKillSwitchDisabledBrowserTest
    : public DetachedWebContentsBrowserTest {
 public:
  DetachedWebContentsKillSwitchDisabledBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        password_change::features::kPasswordChangeHideDetachedWebContents);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(DetachedWebContentsKillSwitchDisabledBrowserTest,
                       StaysVisibleWhenKillSwitchDisabled) {
  DetachedWebContents detached_web_contents(
      GetProfile(), embedded_test_server()->GetURL("/title1.html"));
  content::WebContents* web_contents = detached_web_contents.GetWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(web_contents));

  EXPECT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);
}

}  // namespace
