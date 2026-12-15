// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"

#include <optional>
#include <string_view>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/glic/browser_ui/glic_tab_indicator_helper.h"
#include "chrome/browser/glic/host/glic_features.mojom-features.h"
#include "chrome/browser/glic/test_support/glic_browser_interactive_test.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/tabs/public/tab_alert.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/interactive_test.h"
#include "ui/base/interaction/state_observer.h"
#include "ui/views/interaction/interaction_test_util_views.h"
#include "url/gurl.h"

namespace {
class TabAlertControllerObserver
    : public ui::test::StateObserver<std::optional<tabs::TabAlert>> {
 public:
  TabAlertControllerObserver(BrowserWindowInterface* browser, int tab_index) {
    callback_subscription_ =
        tabs::TabAlertController::From(
            browser->tab_strip_model()->GetTabAtIndex(tab_index))
            ->AddAlertToShowChangedCallback(base::BindRepeating(
                &TabAlertControllerObserver::OnAlertToShowChanged,
                base::Unretained(this)));
  }

  void OnAlertToShowChanged(std::optional<tabs::TabAlert> alert) {
    OnStateObserverStateChanged(alert);
  }

  ~TabAlertControllerObserver() override = default;

 private:
  base::CallbackListSubscription callback_subscription_;
};

DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(TabAlertControllerObserver,
                                    kTab1AlertState);
DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(TabAlertControllerObserver,
                                    kTab2AlertState);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFirstTabId);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSecondTabId);

}  // namespace

// TODO(b/494617834): Fix to work with GlicMultiInstance and re-enable.
class DISABLED_TabAlertControllerInteractiveUiTest
    : public glic::GlicBrowserInteractiveTest {
 public:
  DISABLED_TabAlertControllerInteractiveUiTest() {
    SetGlicPagePath("/glic/test_client/index.html");
    scoped_feature_list_.InitWithFeatures({features::kGlic},
                                          {features::kGlicMultiInstance});
  }
  ~DISABLED_TabAlertControllerInteractiveUiTest() override = default;

  GURL GetTestUrl() const {
    return embedded_test_server()->GetURL("/links.html");
  }

  auto LoadStartingPage(ui::ElementIdentifier id,
                        std::optional<int> tab_index,
                        BrowserSpecifier in_browser) {
    return Steps(InstrumentTab(id, tab_index, in_browser),
                 NavigateWebContents(id, GetTestUrl()));
  }

  auto ClickMockGlicElement(std::string_view selector) {
    return Do([this, selector]() {
      auto* instance = GetOnlyGlicInstance();
      ASSERT_TRUE(instance);
      ASSERT_OK(WaitForGlicClient(instance));
      content::RenderFrameHost* frame = instance->host().GetGuestMainFrame();
      ASSERT_TRUE(frame);
      ASSERT_TRUE(content::ExecJs(
          frame,
          content::JsReplace("document.querySelector($1).click()", selector)));
    });
  }

 protected:
  static constexpr std::string_view kMockGlicContextAccessButton =
      "#contextAccessIndicator";
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(DISABLED_TabAlertControllerInteractiveUiTest,
                       TabAlertControllerAccessingSwitchTabs) {
  RunTestSequence(
      LoadStartingPage(kFirstTabId, 0, GetBrowser()),
      AddInstrumentedTab(kSecondTabId, GetTestUrl()),
      ObserveState(kTab1AlertState, GetBrowser(), 0),
      ObserveState(kTab2AlertState, GetBrowser(), 1),
      Do([this]() { ASSERT_OK(OpenGlicForActiveTab()); }),
      SelectTab(kTabStripElementId, 0),
      ClickMockGlicElement(kMockGlicContextAccessButton),
      WaitForState(kTab1AlertState,
                   std::make_optional(tabs::TabAlert::kGlicAccessing)),
      SelectTab(kTabStripElementId, 1),
      WaitForState(kTab1AlertState, std::nullopt),
      WaitForState(kTab2AlertState,
                   std::make_optional(tabs::TabAlert::kGlicAccessing)));
}

IN_PROC_BROWSER_TEST_F(DISABLED_TabAlertControllerInteractiveUiTest,
                       AlertControllerChangesOnTabMovedBetweenBrowsers) {
#if BUILDFLAG(IS_LINUX)
  if (views::test::InteractionTestUtilSimulatorViews::IsWayland()) {
    GTEST_SKIP()
        << "Programmatic window activation is not supported in the Weston "
           "reference implementation of Wayland used by test bots.";
  }
#endif

  BrowserWindowInterface* const browser2 = CreateAdditionalBrowserWindow();
  RunTestSequence(
      LoadStartingPage(kFirstTabId, 0, GetBrowser()),
      LoadStartingPage(kSecondTabId, 0, browser2),
      Do([this]() { ASSERT_OK(OpenGlicForActiveTabAndDetach()); }),
      ActivateSurface(kBrowserViewElementId),
      ObserveState(kTab1AlertState, GetBrowser(), 0),
      ObserveState(kTab2AlertState, browser2, 0),
      ClickMockGlicElement(kMockGlicContextAccessButton),
      WaitForState(kTab1AlertState,
                   std::make_optional(tabs::TabAlert::kGlicAccessing)),
      InContext(BrowserElements::From(browser2)->GetContext(),
                ActivateSurface(kBrowserViewElementId)),
      WaitForState(kTab1AlertState, std::nullopt),
      InContext(BrowserElements::From(browser2)->GetContext(),
                SelectTab(kTabStripElementId, 0)),
      WaitForState(kTab2AlertState,
                   std::make_optional(tabs::TabAlert::kGlicAccessing)));
}

IN_PROC_BROWSER_TEST_F(DISABLED_TabAlertControllerInteractiveUiTest,
                       GlicSharingUpdatesAlertController) {
  RunTestSequence(
      LoadStartingPage(kFirstTabId, 0, GetBrowser()),
      ObserveState(kTab1AlertState, GetBrowser(), 0), Do([this]() {
        service()->active_instance_sharing_manager().PinTabs(
            {GetTabListInterface()->GetTab(0)->GetHandle()});
      }),
      WaitForState(kTab1AlertState,
                   std::make_optional(tabs::TabAlert::kGlicSharing)),
      Do([this]() {
        service()->active_instance_sharing_manager().UnpinAllTabs();
      }),
      WaitForState(kTab1AlertState, std::nullopt));
}
