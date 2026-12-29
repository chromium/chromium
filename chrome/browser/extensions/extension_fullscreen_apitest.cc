// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_context.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/app_window/app_window.h"
#include "extensions/browser/app_window/app_window_registry.h"
#include "extensions/test/extension_test_message_listener.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/base/ui_base_features.h"
#include "ui/display/display_switches.h"
#include "ui/display/types/display_constants.h"

namespace extensions {

namespace {

class ExtensionFullscreenSizingApiTest : public ExtensionApiTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ExtensionApiTest::SetUpCommandLine(command_line);
    // UpdateWindowSizeExitsFullscreen asserts exact DIP window bounds, which
    // can suffer rounding drift at fractional device scale factors.
    command_line->RemoveSwitch(::switches::kForceDeviceScaleFactor);
    command_line->AppendSwitchASCII(::switches::kForceDeviceScaleFactor, "1");
  }
};

}  // namespace

IN_PROC_BROWSER_TEST_F(ExtensionApiTest,
                       ExtensionFullscreenAccessFail) {
  // Test that fullscreen cannot be accessed from an extension without
  // permission.
  ASSERT_TRUE(RunExtensionTest("fullscreen/no_permission",
                               {.launch_as_platform_app = true}))
      << message_;
}

#if BUILDFLAG(IS_MAC)
// TODO(crbug.com/40415216): Fails on MAC.
#define MAYBE_ExtensionFullscreenAccessPass \
    DISABLED_ExtensionFullscreenAccessPass
#else
#define MAYBE_ExtensionFullscreenAccessPass ExtensionFullscreenAccessPass
#endif  // BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(ExtensionApiTest, MAYBE_ExtensionFullscreenAccessPass) {
  // Test that fullscreen can be accessed from an extension with permission.
  ExtensionTestMessageListener ready_listener("ready");
  ready_listener.SetOnSatisfied(base::BindOnce(
      [](Profile* profile, const ExtensionTestMessageListener* listener,
         const std::string&) {
        AppWindowRegistry::AppWindowList app_windows =
            AppWindowRegistry::Get(profile)->GetAppWindowsForApp(
                listener->extension_id_for_message());
        ASSERT_EQ(1u, app_windows.size());
        content::WebContents* web_contents =
            app_windows.front()->web_contents();
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(
                [](base::WeakPtr<content::WebContents> contents) {
                  if (!contents) {
                    return;
                  }
                  content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(
                      contents.get());
                  content::SimulateMouseClick(
                      contents.get(), 0, blink::WebMouseEvent::Button::kLeft);
                },
                web_contents->GetWeakPtr()));
      },
      base::Unretained(profile()), base::Unretained(&ready_listener)));
  ASSERT_TRUE(RunExtensionTest("fullscreen/has_permission",
                               {.launch_as_platform_app = true}))
      << message_;
}

#if BUILDFLAG(IS_MAC)
// Entering fullscreen is flaky on Mac: http://crbug.com/41378166
#define MAYBE_FocusWindowDoesNotExitFullscreen \
    DISABLED_FocusWindowDoesNotExitFullscreen
#else
#define MAYBE_FocusWindowDoesNotExitFullscreen FocusWindowDoesNotExitFullscreen
#endif
IN_PROC_BROWSER_TEST_F(ExtensionApiTest,
                       MAYBE_FocusWindowDoesNotExitFullscreen) {
  ExclusiveAccessManager::From(browser())->context()->EnterFullscreen(
      url::Origin(),
      EXCLUSIVE_ACCESS_BUBBLE_TYPE_BROWSER_FULLSCREEN_EXIT_INSTRUCTION,
      FullscreenTabParams());
  ASSERT_TRUE(browser()->GetWindow()->IsFullscreen());
  ASSERT_TRUE(RunExtensionTest("window_update/focus")) << message_;
  ASSERT_TRUE(browser()->GetWindow()->IsFullscreen());
}

#if BUILDFLAG(IS_MAC)
// Fails flakily on Mac: http://crbug.com/41064496
#define MAYBE_UpdateWindowSizeExitsFullscreen \
  DISABLED_UpdateWindowSizeExitsFullscreen
#else
#define MAYBE_UpdateWindowSizeExitsFullscreen UpdateWindowSizeExitsFullscreen
#endif  // BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(ExtensionFullscreenSizingApiTest,
                       MAYBE_UpdateWindowSizeExitsFullscreen) {
  ui_test_utils::FullscreenWaiter waiter(browser(),
                                         {.browser_fullscreen = true});
  ExclusiveAccessManager::From(browser())
      ->fullscreen_controller()
      ->ToggleBrowserFullscreenMode(/*user_initiated=*/false);
  waiter.Wait();
  ASSERT_TRUE(browser()->GetWindow()->IsFullscreen());
  ASSERT_TRUE(RunExtensionTest("window_update/sizing")) << message_;
  ASSERT_FALSE(browser()->GetWindow()->IsFullscreen());
}

#if BUILDFLAG(IS_MAC)
// Fails on MAC: http://crbug.com/40415216
#define MAYBE_DisplayModeWindowIsInFullscreen \
  DISABLED_DisplayModeWindowIsInFullscreen
#else
#define MAYBE_DisplayModeWindowIsInFullscreen DisplayModeWindowIsInFullscreen
#endif

IN_PROC_BROWSER_TEST_F(ExtensionApiTest,
                       MAYBE_DisplayModeWindowIsInFullscreen) {
  ASSERT_TRUE(RunExtensionTest("fullscreen/mq_display_mode",
                               {.launch_as_platform_app = true}))
      << message_;
}

}  // namespace extensions
