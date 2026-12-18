// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/browser_ui/glic_tab_indicator_helper.h"

#include <optional>

#include "base/test/run_until.h"
#include "base/types/expected_macros.h"
#include "chrome/browser/glic/host/context/glic_focused_browser_manager_impl.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"
#include "chrome/common/chrome_switches.h"
#include "components/tabs/public/tab_alert.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/button_test_api.h"
#include "url/gurl.h"

namespace glic {

namespace {

tabs::TabAlertController* GetTabAlertControllerForTab(
    BrowserWindowInterface* browser,
    int tab_index) {
  return tabs::TabAlertController::From(
      TabListInterface::From(browser)->GetTab(tab_index));
}

void ClickViewsButton(views::Button* button) {
  ASSERT_TRUE(button);
  views::test::ButtonTestApi(button).NotifyClick(
      ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                     ui::EF_LEFT_MOUSE_BUTTON));
}

}  // namespace

class GlicTabIndicatorHelperMultiInstanceBrowserTest
    : public GlicBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  GlicTabIndicatorHelperMultiInstanceBrowserTest() = default;
  ~GlicTabIndicatorHelperMultiInstanceBrowserTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(::switches::kGlicHostLogging);
  }

  void SetUpOnMainThread() override {
    GlicBrowserTest::SetUpOnMainThread();
    GlicFocusedBrowserManagerImpl::SetTestingModeForTesting(true);
  }

  void TearDownOnMainThread() override {
    GlicFocusedBrowserManagerImpl::SetTestingModeForTesting(false);
    GlicBrowserTest::TearDownOnMainThread();
  }

  GURL GetTestUrl() const {
    return embedded_test_server()->GetURL("/links.html");
  }

  void LoadStartingPage() {
    NavigateTab(*GetTabListInterface()->GetTab(0), GetTestUrl());
  }

  [[nodiscard]] TestResult<GlicInstanceImpl*> OpenGlicInInteractionMode() {
    ASSIGN_OR_RETURN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
    RETURN_IF_ERROR(WaitForGlicClient(instance));
    instance->OnInteractionModeChange(GetParam() ? mojom::WebClientMode::kAudio
                                                 : mojom::WebClientMode::kText);
    return instance;
  }

  std::optional<tabs::TabAlert> ExpectedAlertState() const {
    return GetParam() ? std::make_optional(tabs::TabAlert::kGlicAccessing)
                      : std::make_optional(tabs::TabAlert::kGlicSharing);
  }

  void SetContextAccessIndicatorIfLiveMode(GlicInstanceImpl* instance,
                                           bool enabled) {
    if (!GetParam()) {
      return;
    }
    instance->host().SetContextAccessIndicator(enabled);
  }

  void WaitForTabAlert(BrowserWindowInterface* browser,
                       int tab_index,
                       std::optional<tabs::TabAlert> expected) {
    EXPECT_OK(RunUntilEqual<tabs::TabAlert>(
        [browser, tab_index]() {
          return GetTabAlertControllerForTab(browser, tab_index)
              ->GetAlertToShow()
              .value_or(tabs::TabAlert::kNone);
        },
        expected.value_or(tabs::TabAlert::kNone),
        "Tab alert did not match expected state"));
  }
};

IN_PROC_BROWSER_TEST_P(GlicTabIndicatorHelperMultiInstanceBrowserTest,
                       TabNotAlerted) {
  LoadStartingPage();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  WaitForTabAlert(GetBrowser(), 0,
                  std::make_optional(tabs::TabAlert::kGlicSharing));
}

IN_PROC_BROWSER_TEST_P(GlicTabIndicatorHelperMultiInstanceBrowserTest,
                       TabAlerted) {
  LoadStartingPage();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicInInteractionMode());
  SetContextAccessIndicatorIfLiveMode(instance, true);
  WaitForTabAlert(GetBrowser(), 0, ExpectedAlertState());
}

IN_PROC_BROWSER_TEST_P(GlicTabIndicatorHelperMultiInstanceBrowserTest,
                       TabAlertTurnsOff) {
  LoadStartingPage();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicInInteractionMode());
  SetContextAccessIndicatorIfLiveMode(instance, true);
  WaitForTabAlert(GetBrowser(), 0, ExpectedAlertState());
  SetContextAccessIndicatorIfLiveMode(instance, false);
  WaitForTabAlert(GetBrowser(), 0,
                  std::make_optional(tabs::TabAlert::kGlicSharing));
}

IN_PROC_BROWSER_TEST_P(GlicTabIndicatorHelperMultiInstanceBrowserTest,
                       SecondTabAlerted) {
  LoadStartingPage();
  CreateAndActivateTab(GetTestUrl());
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicInInteractionMode());
  SetContextAccessIndicatorIfLiveMode(instance, true);
  WaitForTabAlert(GetBrowser(), 1, ExpectedAlertState());
  WaitForTabAlert(GetBrowser(), 0, std::nullopt);
}

IN_PROC_BROWSER_TEST_P(GlicTabIndicatorHelperMultiInstanceBrowserTest,
                       NavigatingToInvalidSchemeShouldNotAlert) {
  LoadStartingPage();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicInInteractionMode());
  SetContextAccessIndicatorIfLiveMode(instance, true);
  WaitForTabAlert(GetBrowser(), 0, ExpectedAlertState());

  NavigateTab(*GetTabListInterface()->GetTab(0), GURL("chrome://settings"));
  WaitForTabAlert(GetBrowser(), 0,
                  std::make_optional(tabs::TabAlert::kGlicSharing));
}

IN_PROC_BROWSER_TEST_P(GlicTabIndicatorHelperMultiInstanceBrowserTest,
                       NavigatingToAllowlistedUrlShouldAlert) {
  LoadStartingPage();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicInInteractionMode());
  SetContextAccessIndicatorIfLiveMode(instance, true);
  WaitForTabAlert(GetBrowser(), 0, ExpectedAlertState());

  NavigateTab(*GetTabListInterface()->GetTab(0), GURL("chrome://newtab/"));
  WaitForTabAlert(GetBrowser(), 0, ExpectedAlertState());
}

IN_PROC_BROWSER_TEST_P(GlicTabIndicatorHelperMultiInstanceBrowserTest,
                       AcessingTabAfterOpeningTabSearchDialog) {
  LoadStartingPage();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicInInteractionMode());
  SetContextAccessIndicatorIfLiveMode(instance, true);
  WaitForTabAlert(GetBrowser(), 0, ExpectedAlertState());

  const ui::ElementContext context =
      BrowserElements::From(GetBrowser())->GetContext();
  views::View* tab_search_button =
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kTabSearchButtonElementId, context);
  ClickViewsButton(views::Button::AsButton(tab_search_button));
  ASSERT_TRUE(base::test::RunUntil([context]() {
    return ui::ElementTracker::GetElementTracker()->GetFirstMatchingElement(
               kTabSearchBubbleElementId, context) != nullptr;
  }));

  EXPECT_EQ(GetTabAlertControllerForTab(GetBrowser(), 0)->GetAlertToShow(),
            ExpectedAlertState());
}

IN_PROC_BROWSER_TEST_P(GlicTabIndicatorHelperMultiInstanceBrowserTest,
                       SwitchAlertedTabs) {
  LoadStartingPage();
  CreateAndActivateTab(GetTestUrl());
  ActivateTab(GetTabListInterface()->GetTab(0));
  ASSERT_OK_AND_ASSIGN(auto* first_instance, OpenGlicInInteractionMode());
  SetContextAccessIndicatorIfLiveMode(first_instance, true);
  WaitForTabAlert(GetBrowser(), 0, ExpectedAlertState());

  ActivateTab(GetTabListInterface()->GetTab(1));
  WaitForTabAlert(GetBrowser(), 0, std::nullopt);
  ASSERT_OK_AND_ASSIGN(auto* second_instance, OpenGlicInInteractionMode());
  SetContextAccessIndicatorIfLiveMode(second_instance, true);
  WaitForTabAlert(GetBrowser(), 1, ExpectedAlertState());
}

IN_PROC_BROWSER_TEST_P(GlicTabIndicatorHelperMultiInstanceBrowserTest,
                       AlertChangesOnTabRemoval) {
  LoadStartingPage();
  CreateAndActivateTab(GetTestUrl());
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicInInteractionMode());
  SetContextAccessIndicatorIfLiveMode(instance, true);
  WaitForTabAlert(GetBrowser(), 1, ExpectedAlertState());

  GetTabListInterface()->CloseTab(
      GetTabListInterface()->GetTab(1)->GetHandle());
  EXPECT_EQ(GetTabListInterface()->GetTabCount(), 1);

  // Tab 0 had no instance opened on it in this test sequence.
  WaitForTabAlert(GetBrowser(), 0, std::nullopt);
}

IN_PROC_BROWSER_TEST_P(GlicTabIndicatorHelperMultiInstanceBrowserTest,
                       NavigatingToInvalidSchemeAndBackShouldAlert) {
  LoadStartingPage();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicInInteractionMode());
  SetContextAccessIndicatorIfLiveMode(instance, true);
  WaitForTabAlert(GetBrowser(), 0, ExpectedAlertState());

  NavigateTab(*GetTabListInterface()->GetTab(0), GURL("chrome://settings"));
  WaitForTabAlert(GetBrowser(), 0,
                  std::make_optional(tabs::TabAlert::kGlicSharing));

  NavigateTab(*GetTabListInterface()->GetTab(0), GetTestUrl());
  WaitForTabAlert(GetBrowser(), 0, ExpectedAlertState());
}

// TODO(b/489122337): This test worked with single-instance mode, but does not
// work with MI.
IN_PROC_BROWSER_TEST_P(GlicTabIndicatorHelperMultiInstanceBrowserTest,
                       DISABLED_AlertChangesOnTabMovedBetweenBrowsers) {
  BrowserWindowInterface* const browser1 = GetBrowser();
  LoadStartingPage();
  CreateAndActivateTab(GetTestUrl());
  ActivateTab(GetTabListInterface()->GetTab(0));
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTabAndDetach());
  ASSERT_OK(WaitForGlicClient(instance));
  SetContextAccessIndicatorIfLiveMode(instance, true);
  WaitForTabAlert(browser1, 0, ExpectedAlertState());

  BrowserWindowInterface* const browser2 = CreateAdditionalBrowserWindow();
  chrome::MoveTabsToExistingWindow(browser1, browser2, {0});
  // Tab 0 from browser1 is now index 1 in browser2.
  WaitForTabAlert(browser2, 1,
                  std::make_optional(tabs::TabAlert::kGlicSharing));
  ActivateTab(TabListInterface::From(browser2)->GetTab(1));
  WaitForTabAlert(browser2, 1,
                  std::make_optional(tabs::TabAlert::kGlicSharing));
}

INSTANTIATE_TEST_SUITE_P(,
                         GlicTabIndicatorHelperMultiInstanceBrowserTest,
                         ::testing::Bool(),
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return info.param ? "LiveMode" : "TextMode";
                         });

}  // namespace glic
