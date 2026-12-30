// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/chrome_browser_interface_binders_webui.h"
#include "chrome/browser/new_tab_page/modules/widget_platform/widget_platform.mojom.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search/background/ntp_custom_background_service_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/customize_chrome/side_panel_controller.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/webui/side_panel/customize_chrome/customize_chrome_section.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "mojo/public/cpp/bindings/binder_map.h"
#include "mojo/public/cpp/bindings/generic_pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "ui/base/interaction/element_tracker.h"

class CustomizeChromeSidePanelBrowserTest : public PlatformBrowserTest {
 protected:
  // Activates the browser tab at `index`.
  void ActivateTabAt(int index) {
    TabListInterface* tab_list = GetTabListInterface();
    tab_list->ActivateTab(tab_list->GetTab(index)->GetHandle());
  }

  // Appends a new tab with `url` to the end of the tabstrip.
  void AppendTab(const GURL& url) {
    GetTabListInterface()->OpenTab(url, -1, true);
  }

  // Returns the Customize Chrome side panel controller for the active tab.
  customize_chrome::SidePanelController* GetSidePanelController() {
    return customize_chrome::SidePanelController::Get(
        GetTabListInterface()->GetActiveTab()->GetUnownedUserDataHost());
  }
};

class UnsupportedCustomizeChromeSidePanelBrowserTest
    : public CustomizeChromeSidePanelBrowserTest {
 protected:
  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    PlatformBrowserTest::SetUpBrowserContextKeyedServices(context);
    NtpCustomBackgroundServiceFactory::GetInstance()->SetTestingFactory(context,
                                                                        {});
  }
};

IN_PROC_BROWSER_TEST_F(CustomizeChromeSidePanelBrowserTest,
                       RegisterCustomizeChromeSidePanel) {
  auto* customize_chrome_side_panel_controller = GetSidePanelController();

  // When navigating to the New Tab Page, the Customize Chrome entry should be
  // available
  ASSERT_TRUE(ui_test_utils::NavigateToURL(GetBrowserWindowInterface(),
                                           chrome::ChromeUINewTabURLAsGURL()));
  EXPECT_TRUE(customize_chrome_side_panel_controller
                  ->IsCustomizeChromeEntryAvailable());

  // After calling show, the customize chrome entry should be shown in the side
  // panel
  customize_chrome_side_panel_controller->OpenSidePanel(
      SidePanelOpenTrigger::kAppMenu, CustomizeChromeSection::kAppearance);
  EXPECT_TRUE(
      customize_chrome_side_panel_controller->IsCustomizeChromeEntryShowing());
}

IN_PROC_BROWSER_TEST_F(CustomizeChromeSidePanelBrowserTest,
                       CustomizeChromeSidePanelRemainsOpenAfterNavigation) {
  // Toolbar pinning keeps an open Customize Chrome side panel registered and
  // visible after navigating away from the NTP.
  auto* customize_chrome_side_panel_controller = GetSidePanelController();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(GetBrowserWindowInterface(),
                                           chrome::ChromeUINewTabURLAsGURL()));
  customize_chrome_side_panel_controller->OpenSidePanel(
      SidePanelOpenTrigger::kAppMenu, CustomizeChromeSection::kAppearance);
  EXPECT_TRUE(
      customize_chrome_side_panel_controller->IsCustomizeChromeEntryShowing());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(GetBrowserWindowInterface(),
                                           GURL(chrome::kChromeUISettingsURL)));

  EXPECT_TRUE(customize_chrome_side_panel_controller
                  ->IsCustomizeChromeEntryAvailable());
  EXPECT_TRUE(
      customize_chrome_side_panel_controller->IsCustomizeChromeEntryShowing());
}

IN_PROC_BROWSER_TEST_F(CustomizeChromeSidePanelBrowserTest,
                       ContextualCustomizeChromeSidePanel) {
  SidePanelUI::From(GetBrowserWindowInterface())->DisableAnimationsForTesting();
  // The Customize Chrome side panel should be contextual, opening on one tab
  // should not open it on other tabs.
  AppendTab(chrome::ChromeUINewTabURLAsGURL());
  AppendTab(chrome::ChromeUINewTabURLAsGURL());
  ActivateTabAt(1);
  // Navigate to URL to allow WebUI to load, if not then callback that is set
  // in the New Tab Page constructor and run when
  // OpenSidePanel() is called will not be set.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(GetBrowserWindowInterface(),
                                           chrome::ChromeUINewTabURLAsGURL()));
  auto* customize_chrome_side_panel_controller1 = GetSidePanelController();
  EXPECT_FALSE(
      customize_chrome_side_panel_controller1->IsCustomizeChromeEntryShowing());
  customize_chrome_side_panel_controller1->OpenSidePanel(
      SidePanelOpenTrigger::kAppMenu, CustomizeChromeSection::kAppearance);
  ActivateTabAt(2);
  auto* customize_chrome_side_panel_controller2 = GetSidePanelController();
  EXPECT_FALSE(
      customize_chrome_side_panel_controller2->IsCustomizeChromeEntryShowing());
}

IN_PROC_BROWSER_TEST_F(CustomizeChromeSidePanelBrowserTest,
                       HideCustomizeChromeSidePanel) {
  SidePanelUI::From(GetBrowserWindowInterface())->DisableAnimationsForTesting();
  auto* customize_chrome_side_panel_controller = GetSidePanelController();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(GetBrowserWindowInterface(),
                                           chrome::ChromeUINewTabURLAsGURL()));
  customize_chrome_side_panel_controller->OpenSidePanel(
      SidePanelOpenTrigger::kAppMenu, CustomizeChromeSection::kAppearance);
  EXPECT_TRUE(
      customize_chrome_side_panel_controller->IsCustomizeChromeEntryShowing());
  // After calling hide, the customize chrome entry should be hidden in the side
  // panel
  customize_chrome_side_panel_controller->CloseSidePanel();
  EXPECT_FALSE(
      customize_chrome_side_panel_controller->IsCustomizeChromeEntryShowing());
}

IN_PROC_BROWSER_TEST_F(CustomizeChromeSidePanelBrowserTest,
                       ExplicitlyCloseSidePanel) {
  SidePanelUI::From(GetBrowserWindowInterface())->DisableAnimationsForTesting();
  auto* customize_chrome_side_panel_controller = GetSidePanelController();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(GetBrowserWindowInterface(),
                                           chrome::ChromeUINewTabURLAsGURL()));
  customize_chrome_side_panel_controller->OpenSidePanel(
      SidePanelOpenTrigger::kNewTabPageAutomaticCustomizeChrome,
      CustomizeChromeSection::kUnspecified);
  EXPECT_TRUE(
      customize_chrome_side_panel_controller->IsCustomizeChromeEntryShowing());
  customize_chrome_side_panel_controller->CloseSidePanel();
  EXPECT_FALSE(
      customize_chrome_side_panel_controller->IsCustomizeChromeEntryShowing());

  EXPECT_TRUE(GetProfile()->GetPrefs()->GetBoolean(
      prefs::kNtpCustomizeChromeExplicitlyClosed));
}

IN_PROC_BROWSER_TEST_F(UnsupportedCustomizeChromeSidePanelBrowserTest,
                       DoesNotRegisterCustomizeChromeEntryWhenUnsupported) {
  auto* customize_chrome_side_panel_controller = GetSidePanelController();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(GetBrowserWindowInterface(),
                                           GURL("about:blank")));
  EXPECT_FALSE(customize_chrome_side_panel_controller
                   ->IsCustomizeChromeEntryAvailable());
}

IN_PROC_BROWSER_TEST_F(CustomizeChromeSidePanelBrowserTest,
                       RepeatedNavigationsDoNotReregisterCustomizeChromeEntry) {
  // Repeated navigations keep the original entry instead of replacing it.
  auto* registry =
      SidePanelRegistry::From(GetTabListInterface()->GetActiveTab());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(GetBrowserWindowInterface(),
                                           chrome::ChromeUINewTabURLAsGURL()));
  SidePanelEntry* entry = registry->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kCustomizeChrome));
  ASSERT_NE(entry, nullptr);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(GetBrowserWindowInterface(),
                                           GURL(chrome::kChromeUISettingsURL)));
  EXPECT_EQ(entry, registry->GetEntryForKey(SidePanelEntry::Key(
                       SidePanelEntry::Id::kCustomizeChrome)));
}

IN_PROC_BROWSER_TEST_F(CustomizeChromeSidePanelBrowserTest,
                       CloseAndReplaceEmitCujEvent) {
  SidePanelUI* side_panel_ui = SidePanelUI::From(GetBrowserWindowInterface());
  side_panel_ui->DisableAnimationsForTesting();
  side_panel_ui->SetNoDelaysForTesting(true);
  auto* controller = GetSidePanelController();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(GetBrowserWindowInterface(),
                                           chrome::ChromeUINewTabURLAsGURL()));

  int closed_count = 0;
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
          kCustomizeChromeClosedEventId, kBrowserViewElementId,
          BrowserElements::From(GetBrowserWindowInterface())->GetContext(),
          base::BindLambdaForTesting(
              [&](ui::TrackedElement*) { ++closed_count; }));

  // 1. Explicit `CloseSidePanel()` triggers `kSidePanelClosed` -> emits once.
  controller->OpenSidePanel(SidePanelOpenTrigger::kAppMenu,
                            CustomizeChromeSection::kAppearance);
  ASSERT_TRUE(controller->IsCustomizeChromeEntryShowing());
  controller->CloseSidePanel();
  EXPECT_EQ(1, closed_count);

  // 2. Replacing Customize Chrome with another side panel entry triggers
  // `kReplaced` -> emits once (1 -> 2).
  controller->OpenSidePanel(SidePanelOpenTrigger::kAppMenu,
                            CustomizeChromeSection::kAppearance);
  ASSERT_TRUE(controller->IsCustomizeChromeEntryShowing());
  side_panel_ui->Show(SidePanelEntryId::kBookmarks);
  EXPECT_FALSE(controller->IsCustomizeChromeEntryShowing());
  EXPECT_EQ(2, closed_count);
}

IN_PROC_BROWSER_TEST_F(CustomizeChromeSidePanelBrowserTest,
                       TabSwitchBackgroundedDoesNotEmitCujEvent) {
  SidePanelUI* side_panel_ui = SidePanelUI::From(GetBrowserWindowInterface());
  side_panel_ui->DisableAnimationsForTesting();
  side_panel_ui->SetNoDelaysForTesting(true);
  AppendTab(chrome::ChromeUINewTabURLAsGURL());
  AppendTab(chrome::ChromeUINewTabURLAsGURL());
  ActivateTabAt(1);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(GetBrowserWindowInterface(),
                                           chrome::ChromeUINewTabURLAsGURL()));

  int closed_count = 0;
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
          kCustomizeChromeClosedEventId, kBrowserViewElementId,
          BrowserElements::From(GetBrowserWindowInterface())->GetContext(),
          base::BindLambdaForTesting(
              [&](ui::TrackedElement*) { ++closed_count; }));

  auto* controller = GetSidePanelController();
  controller->OpenSidePanel(SidePanelOpenTrigger::kAppMenu,
                            CustomizeChromeSection::kAppearance);
  ASSERT_TRUE(controller->IsCustomizeChromeEntryShowing());

  // Switching to tab 2 hides Customize Chrome with `kBackgrounded`.
  ActivateTabAt(2);
  EXPECT_EQ(0, closed_count);
}

class CustomizeChromeRefreshBrowserTest
    : public PlatformBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  CustomizeChromeRefreshBrowserTest() {
    feature_list_.InitWithFeatureState(ntp_features::kCustomizeChromeRefresh,
                                       GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Refresh CSS will key off :host-context([customize-chrome-refresh]), so the
// attribute must track the feature state.
IN_PROC_BROWSER_TEST_P(CustomizeChromeRefreshBrowserTest,
                       HtmlElementReflectsFeatureState) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(content::NavigateToURL(
      web_contents, GURL(chrome::kChromeUICustomizeChromeSidePanelURL)));

  EXPECT_EQ(GetParam(), content::EvalJs(web_contents,
                                        "document.documentElement.hasAttribute("
                                        "'customize-chrome-refresh')"));
}

// Changes for Android only must not apply on desktop, with or without the
// refresh.
IN_PROC_BROWSER_TEST_P(CustomizeChromeRefreshBrowserTest,
                       AndroidOnlyChangesDoNotApply) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(content::NavigateToURL(
      web_contents, GURL(chrome::kChromeUICustomizeChromeSidePanelURL)));

  // Desktop side panels draw their own header, so the page must not draw a
  // second one.
  EXPECT_EQ(false, content::EvalJs(web_contents, R"(
      (async () => {
        const app = document.querySelector('customize-chrome-app');
        await app.updateComplete;
        return !!app.shadowRoot.querySelector('#header');
      })())"));

  // Rows that are clickable as a whole hide their title from screen readers.
  EXPECT_EQ(false, content::EvalJs(web_contents, R"(
      document.querySelector('customize-chrome-app')
          .shadowRoot.querySelector('customize-chrome-appearance')
          .shadowRoot.querySelector('#followThemeToggleTitle')
          .hasAttribute('aria-hidden'))"));
}

INSTANTIATE_TEST_SUITE_P(All,
                         CustomizeChromeRefreshBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Enabled" : "Disabled";
                         });

class CustomizeChromeWidgetPlatformBrowserTest
    : public PlatformBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  CustomizeChromeWidgetPlatformBrowserTest() {
    feature_list_.InitWithFeatureState(ntp_features::kNtpWidgetPlatform,
                                       GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(CustomizeChromeWidgetPlatformBrowserTest,
                       RegistersPageHandlerFactoryByFeatureState) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(content::NavigateToURL(
      web_contents, GURL(chrome::kChromeUICustomizeChromeSidePanelURL)));

  content::RenderFrameHost* frame = web_contents->GetPrimaryMainFrame();
  mojo::BinderMapWithContext<content::RenderFrameHost*> map;
  chrome::internal::PopulateChromeWebUIFrameBinders(&map, frame);

  mojo::Remote<ntp::widget_platform::mojom::PageHandlerFactory> remote;
  mojo::GenericPendingReceiver receiver(remote.BindNewPipeAndPassReceiver());
  if (GetParam()) {
    EXPECT_TRUE(map.TryBind(frame, &receiver));
    remote.FlushForTesting();
    EXPECT_TRUE(remote.is_connected());
  } else {
    EXPECT_FALSE(map.TryBind(frame, &receiver));
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         CustomizeChromeWidgetPlatformBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Enabled" : "Disabled";
                         });
