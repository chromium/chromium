// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/default_browser/default_browser_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/default_browser/default_browser_modal_dialog_delegate.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "ui/views/widget/scoped_widget.h"

#if BUILDFLAG(IS_WIN)
#include "base/test/scoped_os_info_override_win.h"
#endif

namespace default_browser {

// Baseline Gerrit CL number of the most recent CL that modified the UI.
constexpr char kScreenshotBaselineCL[] = "7705256";

class DefaultBrowserModalPixelTest : public InteractiveBrowserTest {
 protected:
#if BUILDFLAG(IS_WIN)
  explicit DefaultBrowserModalPixelTest(
      base::test::ScopedOSInfoOverride::Type os_type =
          base::test::ScopedOSInfoOverride::Type::kWin11Pro)
      : os_info_override_(os_type) {}
#else
  DefaultBrowserModalPixelTest() = default;
#endif
  ~DefaultBrowserModalPixelTest() override = default;

  void SetUp() override {
    InitFeatures();
    InteractiveBrowserTest::SetUp();
  }

  virtual void InitFeatures() {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{default_browser::kDefaultBrowserPromptSurfaces,
          {{"prompt_surface", "modal_dialog_without_settings_illustration"}}}},
        /*disabled_features=*/
        {default_browser::kDefaultBrowserPromptSurfacesWin10});
  }

  void TearDownOnMainThread() override {
    dialog_widget_ = views::ScopedWidget();
    InteractiveBrowserTest::TearDownOnMainThread();
  }

  void ShowUi(bool use_settings_illustration, bool can_pin_to_taskbar = false) {
    dialog_widget_ =
        ::default_browser::Show(browser()->GetProfile(),
                                browser()
                                    ->GetTabStripModel()
                                    ->GetActiveWebContents()
                                    ->GetTopLevelNativeWindow(),
                                use_settings_illustration, can_pin_to_taskbar,
                                /*activate_on_show=*/true);
  }

  base::test::ScopedFeatureList feature_list_;

 private:
#if BUILDFLAG(IS_WIN)
  base::test::ScopedOSInfoOverride os_info_override_;
#endif

  views::ScopedWidget dialog_widget_;
};

IN_PROC_BROWSER_TEST_F(DefaultBrowserModalPixelTest,
                       ShowAndVerifyUiWithoutSettingsIllustration) {
  RunTestSequence(
      SetOnIncompatibleAction(
          OnIncompatibleAction::kIgnoreAndContinue,
          "Screenshots not supported in all testing environments."),
      Do([this]() { ShowUi(/*use_settings_illustration=*/false); }),
      InAnyContext(WaitForShow(kDefaultBrowserModalDialogId)),
      InSameContext(ScreenshotSurface(
          kDefaultBrowserModalDialogId,
          /*screenshot_name=*/"DefaultBrowserModalWithoutSettingsIllustration",
          kScreenshotBaselineCL)));
}

IN_PROC_BROWSER_TEST_F(DefaultBrowserModalPixelTest,
                       ShowAndVerifyUiWithSettingsIllustration) {
  RunTestSequence(
      SetOnIncompatibleAction(
          OnIncompatibleAction::kIgnoreAndContinue,
          "Screenshots not supported in all testing environments."),
      Do([this]() { ShowUi(/*use_settings_illustration=*/true); }),
      InAnyContext(WaitForShow(kDefaultBrowserModalDialogId)),
      InSameContext(ScreenshotSurface(
          kDefaultBrowserModalDialogId,
          /*screenshot_name=*/"DefaultBrowserModalWithSettingsIllustration",
          kScreenshotBaselineCL)));
}

#if BUILDFLAG(IS_WIN)
class DefaultBrowserModalWin10PixelTest : public DefaultBrowserModalPixelTest {
 protected:
  DefaultBrowserModalWin10PixelTest()
      : DefaultBrowserModalPixelTest(
            base::test::ScopedOSInfoOverride::Type::kWin10Pro21H1) {}

  void InitFeatures() override {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {default_browser::kDefaultBrowserPromptSurfacesWin10},
        /*disabled_features=*/
        {default_browser::kDefaultBrowserPromptSurfaces});
  }
};

IN_PROC_BROWSER_TEST_F(DefaultBrowserModalWin10PixelTest,
                       ShowAndVerifyUiWithSettingsIllustration) {
  RunTestSequence(SetOnIncompatibleAction(
                      OnIncompatibleAction::kIgnoreAndContinue,
                      "Screenshots not supported in all testing environments."),
                  Do([this]() { ShowUi(/*use_settings_illustration=*/true); }),
                  InAnyContext(WaitForShow(kDefaultBrowserModalDialogId)),
                  InSameContext(ScreenshotSurface(
                      kDefaultBrowserModalDialogId,
                      /*screenshot_name=*/
                      "DefaultBrowserModalWin10WithSettingsIllustration",
                      /*baseline_cl=*/"8982594")));
}
#endif

}  // namespace default_browser
