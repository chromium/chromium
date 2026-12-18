// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "base/command_line.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "build/config/coverage/buildflags.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/test_switches.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "components/omnibox/common/omnibox_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/scoped_page_focus_override.h"

class OmniboxPopupTest : public WebUIMochaBrowserTest {
 protected:
  OmniboxPopupTest() {
    set_test_loader_host(chrome::kChromeUIOmniboxPopupHost);
    // The tests give the page's elements test proxies, so the page must not
    // get its handlers through a `WindowSessionClient`.
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{omnibox::internal::kWebUIOmniboxPopup},
        /*disabled_features=*/{omnibox::internal::kWebUIOmniboxFullPopup,
                               omnibox::kOmniboxWebUIPopupShareAcrossWindows});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(OmniboxPopupTest, App) {
  RunTest("omnibox_popup/app_test.js", "mocha.run();");
}

class OmniboxPopupWindowSessionTest : public OmniboxPopupTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    OmniboxPopupTest::SetUpCommandLine(command_line);
    // Enables `MojoInterfaceInterceptor` for `window_session_test.ts`.
    command_line->AppendSwitchASCII(switches::kEnableBlinkFeatures,
                                    "MojoJSTest");
  }
};

IN_PROC_BROWSER_TEST_F(OmniboxPopupWindowSessionTest, WindowSession) {
  RunTest("omnibox_popup/window_session_test.js", "mocha.run();");
}

class OmniboxPopupFullTest : public WebUIMochaBrowserTest {
 protected:
  OmniboxPopupFullTest() {
    set_test_loader_host(chrome::kChromeUIOmniboxPopupHost);
    // As in `OmniboxPopupTest`, the page must not get its handlers through a
    // `WindowSessionClient`.
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{omnibox::internal::kWebUIOmniboxFullPopup},
        /*disabled_features=*/{omnibox::kOmniboxWebUIPopupShareAcrossWindows});
  }

  // Emulates page focus so the page doesn't see its window's activation flip
  // as other test browsers come and go on the same display, which would run
  // Blink's selection invalidation at arbitrary points in the tests.
  void OnWebContentsAvailable(content::WebContents* web_contents) override {
    focus_override_ =
        std::make_unique<content::ScopedPageFocusOverride>(web_contents);
  }

  void TearDownOnMainThread() override {
    focus_override_.reset();
    WebUIMochaBrowserTest::TearDownOnMainThread();
  }

 private:
  std::unique_ptr<content::ScopedPageFocusOverride> focus_override_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(OmniboxPopupFullTest, App) {
  RunTest("omnibox_popup/full_app_test.js", "mocha.run();");
}

// TODO(crbug.com/587693401): Times out on Linux debug, where the mocha suite
// no longer fits in the 90s test launcher timeout.
#if BUILDFLAG(IS_LINUX) && !defined(NDEBUG)
#define MAYBE_Searchbox DISABLED_Searchbox
#else
#define MAYBE_Searchbox Searchbox
#endif
IN_PROC_BROWSER_TEST_F(OmniboxPopupFullTest, MAYBE_Searchbox) {
  RunTest("omnibox_popup/omnibox_popup_searchbox_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupFullTest, TextfieldModel) {
  RunTest("omnibox_popup/textfield_model_test.js", "mocha.run();");
}

class OmniboxPopupAimTest : public WebUIMochaBrowserTest {
 protected:
  OmniboxPopupAimTest() {
    set_test_loader_host(chrome::kChromeUIOmniboxPopupHost);
    // As in `OmniboxPopupTest`, the page must not get its handlers through a
    // `WindowSessionClient`.
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{omnibox::internal::kWebUIOmniboxAimPopup},
        /*disabled_features=*/{omnibox::kOmniboxWebUIPopupShareAcrossWindows});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(OmniboxPopupAimTest, App) {
  RunTest("omnibox_popup/aim_app_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupAimTest, PopupContextualEntrypointButton) {
  RunTest("omnibox_popup/omnibox_popup_contextual_entrypoint_button_test.js",
          "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupAimTest, PopupContextualEntrypoint) {
  RunTest("omnibox_popup/omnibox_popup_contextual_entrypoint_test.js",
          "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupAimTest, ContextMenuExpander) {
  RunTest("omnibox_popup/context_menu_expander_test.js", "mocha.run();");
}

// TODO(crbug.com/519692372): Investigate why this fails on ChromeOS.
// TODO(crbug.com/532163956): Flaky on Linux Debug.
#if BUILDFLAG(IS_CHROMEOS) || (BUILDFLAG(IS_LINUX) && !defined(NDEBUG))
#define MAYBE_Composebox DISABLED_Composebox
#else
#define MAYBE_Composebox Composebox
#endif
IN_PROC_BROWSER_TEST_F(OmniboxPopupAimTest, MAYBE_Composebox) {
  // TODO(crbug.com/486707998): Remove this skip once the coverage harness
  // crash in DevToolsListener::RetrieveMissingScripts is fixed.
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDevtoolsCodeCoverage)) {
    GTEST_SKIP() << "Skipping test on coverage builders due to harness crash.";
  }

  RunTest("omnibox_popup/omnibox_composebox_test.js", "mocha.run();");
}
