// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#include "build/build_config.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/service/glic_ui_types.h"
#include "chrome/browser/glic/test_support/glic_api_test.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/base_window.h"
#include "url/gurl.h"

namespace glic {
namespace {

class GlicFocusBrowserTest : public GlicApiBrowserTest {
 public:
  GlicFocusBrowserTest()
      : GlicApiBrowserTest(GlicTestJsPath("./glic_focus_browsertest.js")) {}
};

// Regression test for b/475260887. The autofocus <input> element in the client
// page does not receive focus on opening the side panel.
IN_PROC_BROWSER_TEST_F(GlicFocusBrowserTest, testFocusOnSidePanelOpen) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_F(GlicFocusBrowserTest, testFocusOnInvoke) {
  glic::GlicInvokeOptions options(
      glic::Target(*GetTabListInterface()->GetActiveTab()),
      glic::mojom::InvocationSource::kAutofill);
  service()->Invoke(std::move(options));
  ExecuteJsTest();
}

// Regression test for b/504144250. The client page in the side panel does not
// lose page focus.
IN_PROC_BROWSER_TEST_F(GlicFocusBrowserTest, testBlurOnOmniboxFocus) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  chrome::FocusLocationBar(GetBrowserWindowInterface());

  ContinueJsTest();
}

// Regression test for b/593521334. Switching away from a tab destroys the
// focused Glic view, so focus must be given back to Glic when the user returns
// to the tab.
IN_PROC_BROWSER_TEST_F(GlicFocusBrowserTest, testFocusRestoredOnTabSwitchBack) {
  tabs::TabInterface* glic_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ExecuteJsTest({.instance = instance});
  ASSERT_TRUE(instance->HasFocus());

  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK(RunUntilEqual<bool>(
      [&]() { return instance->HasFocus(); }, false,
      "Expected Glic to lose focus when its tab is backgrounded"));

  ActivateTab(glic_tab);
  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, glic_tab));
  ASSERT_OK(RunUntilEqual<bool>(
      [&]() { return instance->HasFocus(); }, true,
      "Expected Glic to regain focus when its tab is activated again"));

  ContinueJsTest({.instance = instance});
}

// Regression test for b/593521334 when the embedder is already active before
// `OnBoundTabActivatedAsync()` runs (for example, Desktop Android's
// synchronous `SidePanelCoordinatorAndroid::OnTabSelected` or an earlier
// foreground activation): `Show()` must still focus the already-active embedder
// for an automatic reshow that asks for focus.
IN_PROC_BROWSER_TEST_F(GlicFocusBrowserTest,
                       testFocusRestoredWhenEmbedderAlreadyActive) {
  tabs::TabInterface* glic_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ExecuteJsTest({.instance = instance});
  ASSERT_TRUE(instance->HasFocus());

  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK(RunUntilEqual<bool>(
      [&]() { return instance->HasFocus(); }, false,
      "Expected Glic to lose focus when its tab is backgrounded"));

  // Activate `glic_tab` (posting `OnBoundTabActivatedAsync()`), then
  // synchronously activate its embedder without requesting focus before the
  // posted task runs so `OnBoundTabActivatedAsync()` exercises the
  // already-active `Show()` branch.
  ActivateTab(glic_tab);
  ShowOptions reshow_without_focus = ShowOptions::ForSidePanel(*glic_tab);
  reshow_without_focus.invocation_source =
      mojom::InvocationSource::kReshowInactive;
  reshow_without_focus.focus_on_show = false;
  instance->Show(reshow_without_focus);
  ASSERT_EQ(instance->GetActiveEmbedderTabForTesting(), glic_tab);
  ASSERT_FALSE(instance->HasFocus());

  ASSERT_OK(RunUntilEqual<bool>(
      [&]() { return instance->HasFocus(); }, true,
      "Expected Glic to regain focus via the already-active Show() branch"));

  ContinueJsTest({.instance = instance});
}

// Glic must not take focus when the user returns to a tab whose side panel did
// not hold focus when they left it.
IN_PROC_BROWSER_TEST_F(GlicFocusBrowserTest,
                       testFocusNotStolenOnTabSwitchBack) {
  tabs::TabInterface* glic_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ExecuteJsTest({.instance = instance});

  chrome::FocusLocationBar(GetBrowserWindowInterface());
  ASSERT_OK(RunUntilEqual<bool>([&]() { return instance->HasFocus(); }, false,
                                "Expected Glic to lose focus to the omnibox"));

  CreateAndActivateTab(GURL("about:blank"));
  ActivateTab(glic_tab);
  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, glic_tab));
  // Focusing the side panel is delayed, so give a wrong focus request time to
  // land.
  WaitForDuration(TestTimeouts::tiny_timeout());
  EXPECT_FALSE(instance->HasFocus());

  ContinueJsTest({.instance = instance});
}

// Regression test for b/448896996. Returning to a tab in an inactive browser
// window must not restore focus to Glic or raise the inactive window.
IN_PROC_BROWSER_TEST_F(GlicFocusBrowserTest,
                       testFocusNotStolenInInactiveWindow) {
  TabListInterface* first_tab_list = GetTabListInterface();
  tabs::TabInterface* glic_tab = first_tab_list->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ExecuteJsTest({.instance = instance});
  ASSERT_TRUE(instance->HasFocus());

  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK(RunUntilEqual<bool>(
      [&]() { return instance->HasFocus(); }, false,
      "Expected Glic to lose focus when its tab is backgrounded"));

  BrowserWindowInterface* second_window = CreateAdditionalBrowserWindow();
  ASSERT_TRUE(second_window);
  ASSERT_OK(RunUntilEqual<bool>(
      [&]() { return GetBrowserWindowInterface()->GetWindow()->IsActive(); },
      false, "Expected first browser window to lose activation"));

  first_tab_list->ActivateTab(glic_tab->GetHandle());
  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, glic_tab));
  WaitForDuration(TestTimeouts::tiny_timeout());
  EXPECT_FALSE(instance->HasFocus());
  EXPECT_FALSE(GetBrowserWindowInterface()->GetWindow()->IsActive());
  EXPECT_TRUE(second_window->GetWindow()->IsActive());

  ContinueJsTest({.instance = instance});
}

// Activating a Split View tab (for instance by clicking directly into the
// inactive split page) must not pull focus back into Glic.
IN_PROC_BROWSER_TEST_F(GlicFocusBrowserTest, testFocusNotStolenInSplitView) {
  tabs::TabInterface* glic_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ExecuteJsTest({.instance = instance});
  ASSERT_TRUE(instance->HasFocus());

  tabs::TabInterface* split_partner = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK(RunUntilEqual<bool>(
      [&]() { return instance->HasFocus(); }, false,
      "Expected Glic to lose focus when its tab is backgrounded"));

  TabStripModel* tab_strip_model =
      GetBrowserWindowInterface()->GetTabStripModel();
  tab_strip_model->AddToNewSplit(
      {tab_strip_model->GetIndexOfTab(glic_tab)},
      split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  ASSERT_TRUE(glic_tab->IsSplit());
  ASSERT_TRUE(split_partner->IsSplit());

  // Activate `glic_tab` in the split, focus Glic, switch to the split partner,
  // and switch back to `glic_tab`. Focus must not be restored to Glic.
  ActivateTab(glic_tab);
  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, glic_tab));
  ASSERT_OK(FocusGlic(instance));
  ASSERT_TRUE(instance->HasFocus());

  ActivateTab(split_partner);
  ASSERT_OK(RunUntilEqual<bool>(
      [&]() { return instance->HasFocus(); }, false,
      "Expected Glic to lose focus when switching to the split partner tab"));

  ActivateTab(glic_tab);
  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, glic_tab));
  WaitForDuration(TestTimeouts::tiny_timeout());
  EXPECT_FALSE(instance->HasFocus());

  ContinueJsTest({.instance = instance});
}

class GlicReloadFocusBrowserTest : public GlicFocusBrowserTest,
                                   public testing::WithParamInterface<bool> {
 public:
  GlicReloadFocusBrowserTest() {
    scoped_feature_list_.InitWithFeatureState(
        features::kGlicNativeLoadingPlaceholder, GetParam());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Regression test for b/583963962. Reloading an open Glic panel detaches the
// old WebContents before attaching the replacement; focus must remain in Glic
// when Glic held focus, and must not be stolen when another view held focus.
IN_PROC_BROWSER_TEST_P(GlicReloadFocusBrowserTest, testFocusPreservedOnReload) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitUntilGuestIsShowing(instance));
  ExecuteJsTest();

  instance->host().Reload();
  ASSERT_OK(WaitUntilGuestIsShowing(instance));
  ExecuteJsTest();

  // Moving focus to the location bar mid-reload must not be clobbered when the
  // replacement guest finishes loading.
  instance->host().Reload();
  chrome::FocusLocationBar(GetBrowser());
  ASSERT_OK(RunUntilEqual<bool>([&]() { return instance->HasFocus(); }, false,
                                "Expected Glic to lose focus mid-reload"));
  ASSERT_OK(WaitUntilGuestIsShowing(instance));
  EXPECT_FALSE(instance->HasFocus());

  // Reloading while the location bar already holds focus must not steal focus.
  instance->host().Reload();
  ASSERT_OK(WaitUntilGuestIsShowing(instance));
  EXPECT_FALSE(instance->HasFocus());
}

IN_PROC_BROWSER_TEST_P(GlicReloadFocusBrowserTest,
                       testFocusPreservedOnDetachedReload) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTabAndDetach());
  ASSERT_OK(WaitUntilGuestIsShowing(instance));
  ExecuteJsTest();

  instance->host().Reload();
  ASSERT_OK(WaitUntilGuestIsShowing(instance));
  ExecuteJsTest();

  // Activating the browser window mid-reload must not be clobbered when the
  // replacement guest finishes loading.
  instance->host().Reload();
  GetBrowser()->GetWindow()->Activate();
  ASSERT_OK(RunUntilEqual<bool>(
      [&]() { return instance->HasFocus(); }, false,
      "Expected detached Glic window to lose active focus mid-reload"));
  ASSERT_OK(WaitUntilGuestIsShowing(instance));
  EXPECT_FALSE(instance->HasFocus());

  // Reloading while the detached window is already inactive must not steal
  // window activation.
  instance->host().Reload();
  ASSERT_OK(WaitUntilGuestIsShowing(instance));
  EXPECT_FALSE(instance->HasFocus());
}

INSTANTIATE_TEST_SUITE_P(All,
                         GlicReloadFocusBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "NativePlaceholder"
                                             : "WebUiLoader";
                         });

}  // namespace
}  // namespace glic
