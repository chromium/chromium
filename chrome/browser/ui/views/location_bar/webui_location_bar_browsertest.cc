// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/location_bar/webui_location_bar.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_scheme_classifier.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/find_bar/find_bar_controller.h"
#include "chrome/browser/ui/initial_webui/initial_webui_manager.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/page_action/action_ids.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/page_action/page_action_model.h"
#include "chrome/browser/ui/page_action/page_action_observer.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_bubble_view.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_page_action_controller.h"
#include "chrome/browser/ui/views/bubble_anchor_util_views.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/page_action/test_support/page_action_test_accessor.h"
#include "chrome/browser/ui/views/page_action/webui_page_action_control.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/webui/webui_toolbar/utils/toolbar_button_utils.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/find_in_page/find_types.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/tabs/public/tab_interface.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "ui/actions/actions.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/pointer/touch_ui_controller.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider_manager.h"
#include "ui/color/color_recipe.h"
#include "ui/gfx/color_utils.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/webui/tracked_element/tracked_element_web_ui.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_MAC)
#include "base/test/bind.h"
#include "chrome/browser/apps/app_shim/app_shim_host_mac.h"
#include "chrome/browser/apps/app_shim/app_shim_manager_mac.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/ui/content_settings/content_setting_image_model.h"
#include "chrome/browser/ui/views/location_bar/webui_content_setting_image_control.h"
#include "chrome/browser/web_applications/test/os_integration_test_override_impl.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/services/mac_notifications/public/mojom/mac_notifications.mojom.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/webapps/common/web_app_id.h"
#endif

namespace {

class TestLocationBarObserver : public LocationBar::Observer {
 public:
  explicit TestLocationBarObserver(base::OnceClosure on_bounds_changed)
      : on_bounds_changed_(std::move(on_bounds_changed)) {}

  void OnLocationBarBoundsChanged() override {
    ASSERT_FALSE(on_bounds_changed_.is_null());
    std::move(on_bounds_changed_).Run();
  }

 private:
  base::OnceClosure on_bounds_changed_;
};

constexpr char kCheckContentSettingIconShowingLabelScript[] = R"(
      (() => {
        const icons = Array.from(
          document.querySelector('toolbar-app')?.
            shadowRoot?.querySelector('location-bar')?.
            shadowRoot?.querySelector('content-settings-icons')?.
            shadowRoot?.querySelectorAll('content-setting-icon') || []
        );
        return icons.length > 0 && icons.some(icon => {
          return icon.hasAttribute('should-show-label');
        });
      })()
)";

constexpr char kCheckHasContentSettingIconScript[] = R"(
      (() => {
        const icons = Array.from(
          document.querySelector('toolbar-app')?.
            shadowRoot?.querySelector('location-bar')?.
            shadowRoot?.querySelector('content-settings-icons')?.
            shadowRoot?.querySelectorAll('content-setting-icon') || []
        );
        return icons.length > 0;
      })()
)";

class WebUILocationBarBrowserTest : public InProcessBrowserTest {
 public:
  WebUILocationBarBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIReloadButton,
         features::kWebUILocationBar},
        {});
  }

  LocationBar* GetLocationBar() {
    return BrowserView::GetBrowserViewForBrowser(browser())->GetLocationBar();
  }

  WebUIToolbarWebView* GetWebUIToolbarWebView() {
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->toolbar_button_provider()
        ->GetWebUIToolbarViewForTesting();
  }

  content::WebContents* GetWebUIToolbarWebContents() {
    return GetWebUIToolbarWebView()->web_contents();
  }

  struct ShownPageAction {
    raw_ptr<page_actions::PageActionController> controller = nullptr;
    raw_ptr<const page_actions::PageActionModelInterface> model = nullptr;
  };

  ShownPageAction ShowPageActionWithChip(
      actions::ActionId action_id,
      const std::u16string& text,
      page_actions::PageActionObserver* observer) {
    WaitForInitialWebUIToolbar(browser());

    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(web_contents);
    auto* controller = page_actions::PageActionController::From(tab);
    EXPECT_TRUE(controller);
    if (!controller) {
      return {};
    }

    actions::ActionItem* action_item = actions::ActionManager::Get().FindAction(
        action_id, BrowserActions::From(browser())->root_action_item());
    EXPECT_TRUE(action_item);
    if (!action_item) {
      return {};
    }
    action_item->SetVisible(true);
    action_item->SetEnabled(true);
    if (action_item->GetImage().IsEmpty()) {
      action_item->SetImage(
          ui::ImageModel::FromVectorIcon(vector_icons::kFeedbackIcon));
    }
    controller->OverrideText(action_id, text);

    auto* location_bar = static_cast<WebUILocationBar*>(GetLocationBar());
    const page_actions::PageActionModelInterface* model =
        location_bar->page_action_control().GetObservedModel(action_id);
    EXPECT_TRUE(model);
    if (!model) {
      return {};
    }

    observer->RegisterAsPageActionObserver(*controller);

    controller->Show(action_id);
    controller->ShowSuggestionChip(action_id, {.should_animate = false});
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return observer->GetCurrentPageActionState().chip_showing;
    })) << "visible="
        << model->GetVisible()
        << " should_show_chip=" << model->ShouldShowSuggestionChip()
        << " is_chip_showing=" << model->IsChipShowing();
    EXPECT_TRUE(model->IsChipShowing());
    return {controller, model};
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest, GetAnchor) {
  WaitForInitialWebUIToolbar(browser());

  auto* location_bar = GetLocationBar();

  // Wait until visible.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return location_bar->GetAnchorOrNull(); }));
  ui::TrackedElement* anchor = location_bar->GetAnchorOrNull();
  ASSERT_TRUE(anchor);
  ASSERT_TRUE(anchor->IsA<ui::TrackedElementWebUI>());
  EXPECT_FALSE(
      bubble_anchor_util::IsHighlightable(views::BubbleAnchor(anchor)));
  gfx::Rect location_bar_rect = anchor->GetScreenBounds();
  // Check that the anchor is the expected height, and closely to the right of
  // the reload button, with the expected margin.
  EXPECT_EQ(location_bar_rect.height(),
            GetLayoutConstant(LayoutConstant::kLocationBarHeight))
      << location_bar_rect.ToString();

  ui::TrackedElement* reload =
      BrowserElements::From(browser())->GetElement(kReloadButtonElementId);
  ASSERT_TRUE(reload);
  EXPECT_TRUE(bubble_anchor_util::IsHighlightable(views::BubbleAnchor(reload)));
  gfx::Rect reload_rect = reload->GetScreenBounds();
  EXPECT_EQ(location_bar_rect.x() - reload_rect.right(),
            GetLayoutConstant(LayoutConstant::kLocationBarMargin))
      << location_bar_rect.ToString() << " " << reload_rect.ToString();
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest, Accessors) {
  auto* location_bar = GetLocationBar();
  EXPECT_EQ(browser(), location_bar->GetBrowser());
  EXPECT_EQ(browser()->GetProfile(), location_bar->GetProfile());
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest, Bounds) {
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  auto* location_bar = GetLocationBar();

  WaitForInitialWebUIToolbar(browser());

  // Wait until visible.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return location_bar->GetAnchorOrNull(); }));

  // Since GetAnchor() is tested, we can partly rely on it.
  gfx::Rect screen_bounds = location_bar->BoundsInScreen();
  EXPECT_EQ(screen_bounds, location_bar->GetAnchorOrNull()->GetScreenBounds());
  // Also should be kinda wide.
  EXPECT_GT(screen_bounds.width(), browser_view->width() / 2);

  gfx::Rect relative_bounds = location_bar->Bounds();
  EXPECT_EQ(relative_bounds.size(), screen_bounds.size());

  ToolbarButtonProvider* toolbar_button_provider = browser_view->toolbar();
  auto* webview = toolbar_button_provider->GetWebUIToolbarViewForTesting();

  gfx::Vector2d offset =
      screen_bounds.origin() - webview->GetBoundsInScreen().origin();
  EXPECT_EQ(offset.x(), relative_bounds.x());
  EXPECT_EQ(offset.y(), relative_bounds.y());

  // Make sure that bounds change observer gets notified.
  base::RunLoop run_loop;
  TestLocationBarObserver bounds_observer(run_loop.QuitClosure());
  base::ScopedObservation<LocationBar, LocationBar::Observer> obs(
      &bounds_observer);
  obs.Observe(location_bar);
  browser_view->SetSize(
      gfx::Size(browser_view->width() - 100, browser_view->height()));
  run_loop.Run();
}

// Test that basic state management of the omnibox works --- e.g. it gets
// the URL as its state when navigating and switching tabs.
IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest, BasicOmniboxState) {
  WaitForInitialWebUIToolbar(browser());
  LocationBar* location_bar = GetLocationBar();
  auto* tab_strip_model = browser()->GetTabStripModel();

  auto* omnibox = location_bar->GetOmniboxView();
  ASSERT_TRUE(omnibox);
  EXPECT_EQ("about:blank", base::UTF16ToUTF8(omnibox->GetText()));

  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  tab_strip_model->SelectTabAt(1);

  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://version")));
  EXPECT_EQ("chrome://version", base::UTF16ToUTF8(omnibox->GetText()));

  tab_strip_model->SelectTabAt(0);
  EXPECT_EQ("about:blank", base::UTF16ToUTF8(omnibox->GetText()));
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://chrome-urls")));
  EXPECT_EQ("chrome://chrome-urls", base::UTF16ToUTF8(omnibox->GetText()));

  tab_strip_model->SelectTabAt(1);
  EXPECT_EQ("chrome://version", base::UTF16ToUTF8(omnibox->GetText()));
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest, OmniboxPopupOpenClose) {
  WaitForInitialWebUIToolbar(browser());
  auto* omnibox_controller = BrowserWindow::FromBrowser(browser())
                                 ->GetLocationBar()
                                 ->GetOmniboxController();
  ASSERT_TRUE(omnibox_controller);
  // Check for shown suggestions rather than `IsPopupOpen()`: the Full WebUI
  // omnibox's popup stays open while the omnibox has focus, even without
  // suggestions.
  EXPECT_FALSE(omnibox_controller->IsPopupShowingSuggestions());

  // Open the popup.
  omnibox_controller->edit_model()->SetUserText(u"example");
  AutocompleteInput input(
      u"example", metrics::OmniboxEventProto::BLANK,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  input.set_omit_asynchronous_matches(true);
  omnibox_controller->StartAutocomplete(input);
  EXPECT_TRUE(omnibox_controller->IsPopupShowingSuggestions());

  // Close the popup.
  omnibox_controller->StopAutocomplete(/*clear_result=*/true);
  EXPECT_FALSE(omnibox_controller->IsPopupShowingSuggestions());
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest, LocationIcon) {
  WaitForInitialWebUIToolbar(browser());
  LocationBar* location_bar = GetLocationBar();
  location_bar->UpdateWithoutTabRestore();
  auto* omnibox = location_bar->GetOmniboxView();
  ASSERT_TRUE(omnibox);
  EXPECT_EQ("about:blank", base::UTF16ToUTF8(omnibox->GetText()));

  const char kGetIcon[] = R"(
      (() => {
        const locIcon = document.querySelector('toolbar-app')?.
          shadowRoot?.querySelector('location-bar')?.
          shadowRoot?.querySelector('location-icon');
        if (!locIcon) return "";
        if (locIcon.hasAttribute('glow-up-active')) {
          return locIcon.shadowRoot?.querySelector('cr-icon#icon')?.icon || "";
        }
        return locIcon.shadowRoot?.querySelector('icon-from-table')?.
          shadowRoot?.querySelector('cr-icon')?.
          icon || "";
      })()
    )";

  ASSERT_TRUE(base::test::RunUntil([&]() {
    std::string icon =
        content::EvalJs(GetWebUIToolbarWebContents(), kGetIcon).ExtractString();
    return icon == "webui-toolbar:info" ||
           icon == "webui-toolbar:info_glow_up_forward" ||
           icon == "webui-toolbar:info_glow_up_reverse";
  }));

  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://version")));
  EXPECT_EQ("chrome://version", base::UTF16ToUTF8(omnibox->GetText()));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(), kGetIcon)
               .ExtractString() == "webui-toolbar:chrome_product";
  }));
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest, PageActionNavigation) {
  WaitForInitialWebUIToolbar(browser());
  auto* location_bar = static_cast<WebUILocationBar*>(GetLocationBar());
  auto& control = location_bar->page_action_control();

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(web_contents);
  auto* controller = page_actions::PageActionController::From(tab);

  controller->Show(kActionAiMode);
  EXPECT_FALSE(control.GetPageActionStates().empty());

  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://version")));

  web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  tab = tabs::TabInterface::GetFromContents(web_contents);
  controller = page_actions::PageActionController::From(tab);

  controller->Show(kActionAiMode);
  EXPECT_FALSE(control.GetPageActionStates().empty());
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest,
                       PageActionTestAccessorChipVisibility) {
  WaitForInitialWebUIToolbar(browser());
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(web_contents);
  auto* controller = page_actions::PageActionController::From(tab);

  actions::ActionId action_id = kActionAiMode;
  page_actions::PageActionTestAccessor accessor(browser(), action_id);

  // Initially, the page action is not visible.
  EXPECT_FALSE(accessor.GetVisible());
  EXPECT_FALSE(accessor.ShouldShowSuggestionChip());
  EXPECT_FALSE(accessor.IsIconVisible());

  // Show as an icon (not a chip).
  controller->Show(action_id);
  EXPECT_TRUE(accessor.GetVisible());
  EXPECT_FALSE(accessor.ShouldShowSuggestionChip());
  EXPECT_TRUE(accessor.IsIconVisible());

  // Show suggestion chip.
  controller->ShowSuggestionChip(action_id);
  EXPECT_TRUE(accessor.GetVisible());
  EXPECT_TRUE(accessor.ShouldShowSuggestionChip());
  EXPECT_FALSE(accessor.IsIconVisible());

  // Hide the suggestion chip back to icon mode.
  controller->HideSuggestionChip(action_id);
  EXPECT_TRUE(accessor.GetVisible());
  EXPECT_FALSE(accessor.ShouldShowSuggestionChip());
  EXPECT_TRUE(accessor.IsIconVisible());

  // Hide the page action completely.
  controller->Hide(action_id);
  EXPECT_FALSE(accessor.GetVisible());
  EXPECT_FALSE(accessor.ShouldShowSuggestionChip());
  EXPECT_FALSE(accessor.IsIconVisible());
}

// Display all available page actions and check that a button is rendered.
IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest, AllPageActionsPresent) {
  WaitForInitialWebUIToolbar(browser());
  auto* location_bar = static_cast<WebUILocationBar*>(GetLocationBar());
  auto& control = location_bar->page_action_control();

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(web_contents);
  auto* controller = page_actions::PageActionController::From(tab);

  constexpr char kGetPageActionIconsScript[] = R"(
    Array.from(document.querySelector('toolbar-app')?.
      shadowRoot?.querySelector('location-bar')?.
      shadowRoot?.querySelector('page-action-icons')?.
      shadowRoot?.querySelectorAll('page-action-icon') || [])
  )";

  for (actions::ActionId action_id : page_actions::kActionIds) {
    SCOPED_TRACE(action_id);
    if (!controller->ActionExists(action_id)) {
      continue;
    }
    // Enable and make the action item visible.
    actions::ActionItem* action_item = actions::ActionManager::Get().FindAction(
        action_id, BrowserActions::From(browser())->root_action_item());
    if (action_item) {
      action_item->SetVisible(true);
      action_item->SetEnabled(true);
      // Add a static vector image if the action item has none, except leave the
      // fake one without an image.
      if (action_item->GetImage().IsEmpty() &&
          action_id != kActionFakePageActionForDebug) {
        action_item->SetImage(
            ui::ImageModel::FromVectorIcon(vector_icons::kFeedbackIcon));
      }
    }
    controller->Show(action_id);
    EXPECT_FALSE(control.GetPageActionStates().empty());

    // Verify the button appears.
    const bool is_fake_action = (action_id == kActionFakePageActionForDebug);
    const int mojom_id =
        static_cast<int>(webui_toolbar::ActionIdToMojomPageActionId(action_id));
    const std::string kCheckButtonJs =
        content::JsReplace(base::StrCat({kGetPageActionIconsScript, R"(
            .some(icon => {
              if (!icon.state || icon.state.pageActionId !== $1) {
                return false;
              }
              const button = icon.shadowRoot?.querySelector(
                  'toolbar-chip-button');
              if (!button) {
                return false;
              }
              if ($2) {
                return true;
              }
              const iconFromTable = icon.shadowRoot?.querySelector(
                  'icon-from-table');
              if (!iconFromTable) {
                return false;
              }
              const container = iconFromTable.shadowRoot?.querySelector(
                  '#container');
              if (!container) return false;

              // Ensure the icon properly resolved and rendered its SVG
              // contents. If an SVG is missing from the WebUI iconset
              // bundle, this will fail.
              const crIcon = container.querySelector('cr-icon');
              if (crIcon) {
                return !!crIcon.shadowRoot?.querySelector('svg');
              }

              // Fallback for non-vector icons.
              return true;
            });
        )"}),
                           mojom_id, is_fake_action);

    EXPECT_TRUE(base::test::RunUntil([&]() {
      // While we're waiting, the page action can be hidden by other code, e.g.
      // AiModePageActionController and ZoomViewController, so continue to
      // request it be shown. Show() dedups requests so there shouldn't be a
      // cost to re-requesting.
      controller->Show(action_id);
      return content::EvalJs(GetWebUIToolbarWebContents(), kCheckButtonJs)
          .ExtractBool();
    })) << "Failed to find page action button in HTML for action id: "
        << action_id;

    controller->Hide(action_id);
    const std::string kCheckButtonHiddenJs =
        content::JsReplace(base::StrCat({"!", kGetPageActionIconsScript, R"(
            .some(icon => icon.state && icon.state.pageActionId === $1);
        )"}),
                           mojom_id);
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return content::EvalJs(GetWebUIToolbarWebContents(), kCheckButtonHiddenJs)
          .ExtractBool();
    })) << "Failed to hide page action button in HTML for action id: "
        << action_id;
  }
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest,
                       ContentSettingIconAnimation) {
  WaitForInitialWebUIToolbar(browser());
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Block content on active WebContents to trigger content setting icons.
  auto* content_settings =
      content_settings::PageSpecificContentSettings::GetForFrame(
          web_contents->GetPrimaryMainFrame());
  content_settings->BlockAllContentForTesting();

  constexpr char kCheckIconScript[] = R"(
      (() => {
        const icons = Array.from(
          document.querySelector('toolbar-app')?.
            shadowRoot?.querySelector('location-bar')?.
            shadowRoot?.querySelector('content-settings-icons')?.
            shadowRoot?.querySelectorAll('content-setting-icon') || []
        );
        return icons.length > 0;
      })()
  )";

  EXPECT_TRUE(base::test::RunUntil([&]() {
    GetLocationBar()->Update(web_contents);
    return content::EvalJs(GetWebUIToolbarWebContents(), kCheckIconScript)
        .ExtractBool();
  }));

  // Trigger an additional update on the same web contents to ensure stability.
  GetLocationBar()->Update(web_contents);

  // Verify that icons exist and animation state is stable.
  EXPECT_TRUE(content::EvalJs(GetWebUIToolbarWebContents(), kCheckIconScript)
                  .ExtractBool());
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest,
                       StarredPageActionIconColor) {
  WaitForInitialWebUIToolbar(browser());

  auto* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);

  page_actions::WebUIPageActionControl control(
      BrowserActions::From(browser())->root_action_item());
  control.Init(GetWebUIToolbarWebView());
  control.UpdateController(
      browser()->GetTabStripModel()->GetActiveWebContents());

  auto* bookmark_controller = BookmarkPageActionController::From(tab);
  ASSERT_TRUE(bookmark_controller);

  // Set unstarred:
  bookmark_controller->URLStarredChanged(
      browser()->GetTabStripModel()->GetActiveWebContents(), /*starred=*/false,
      /*is_bookmark_added_or_removed=*/false);
  auto states_unstarred = control.GetPageActionStates();
  auto it_unstarred = std::find_if(
      states_unstarred.begin(), states_unstarred.end(), [](const auto& state) {
        return state->page_action_id ==
               toolbar_ui_api::mojom::PageActionId::kActionBookmarkThisTab;
      });
  ASSERT_NE(it_unstarred, states_unstarred.end());

  auto fetcher_unstarred = GetWebUIToolbarWebView()->GetIconTableFetcher();
  auto full_state_unstarred = fetcher_unstarred->GetFullState();
  auto icon_update_unstarred = std::find_if(
      full_state_unstarred.begin(), full_state_unstarred.end(),
      [&](const toolbar_ui_api::mojom::IconUpdatePtr& update) {
        return update->handle_id == (*it_unstarred)->icon.HandleId().value();
      });
  EXPECT_TRUE((*icon_update_unstarred)->color.has_value());

  // Set starred:
  bookmark_controller->URLStarredChanged(
      browser()->GetTabStripModel()->GetActiveWebContents(), /*starred=*/true,
      /*is_bookmark_added_or_removed=*/false);
  auto states_starred = control.GetPageActionStates();
  auto it_starred = std::find_if(
      states_starred.begin(), states_starred.end(), [](const auto& state) {
        return state->page_action_id ==
               toolbar_ui_api::mojom::PageActionId::kActionBookmarkThisTab;
      });
  ASSERT_NE(it_starred, states_starred.end());

  auto fetcher_starred = GetWebUIToolbarWebView()->GetIconTableFetcher();
  auto full_state_starred = fetcher_starred->GetFullState();
  auto icon_update_starred = std::find_if(
      full_state_starred.begin(), full_state_starred.end(),
      [&](const toolbar_ui_api::mojom::IconUpdatePtr& update) {
        return update->handle_id == (*it_starred)->icon.HandleId().value();
      });
  ASSERT_NE(icon_update_starred, full_state_starred.end());
  const SkColor expected_color =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetColorProvider()
          ->GetColor(ui::kColorFocusableBorderFocused);
  EXPECT_EQ((*icon_update_starred)->color, expected_color);
  EXPECT_NE((*icon_update_unstarred)->color, (*icon_update_starred)->color);
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest,
                       StarredPageActionLowContrastBlending) {
  // Override ColorProvider to simulate a low-contrast custom theme where both
  // the toolbar background (`kColorToolbar`) and the accent color
  // (`ui::kColorFocusableBorderFocused`) are set to identical blue, resulting
  // in an initial contrast ratio of 1:1.
  ui::ColorProviderManager::Get().AppendColorProviderInitializer(
      base::BindRepeating(
          [](ui::ColorProvider* provider, const ui::ColorProviderKey& key) {
            ui::ColorMixer& mixer = provider->AddMixer();
            mixer[kColorToolbar] = {SK_ColorBLUE};
            mixer[ui::kColorFocusableBorderFocused] = {SK_ColorBLUE};
          }));
  BrowserView::GetBrowserViewForBrowser(browser())->GetWidget()->ThemeChanged();

  auto* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  BookmarkPageActionController::From(tab)->URLStarredChanged(
      browser()->GetTabStripModel()->GetActiveWebContents(), /*starred=*/true,
      /*is_bookmark_added_or_removed=*/false);

  page_actions::WebUIPageActionControl control(
      BrowserActions::From(browser())->root_action_item());
  control.Init(GetWebUIToolbarWebView());
  control.UpdateController(
      browser()->GetTabStripModel()->GetActiveWebContents());

  auto states = control.GetPageActionStates();
  auto it = std::find_if(states.begin(), states.end(), [](const auto& state) {
    return state->page_action_id ==
           toolbar_ui_api::mojom::PageActionId::kActionBookmarkThisTab;
  });
  ASSERT_NE(it, states.end());

  auto full_state =
      GetWebUIToolbarWebView()->GetIconTableFetcher()->GetFullState();
  auto icon_update =
      std::find_if(full_state.begin(), full_state.end(),
                   [&](const toolbar_ui_api::mojom::IconUpdatePtr& update) {
                     return update->handle_id == (*it)->icon.HandleId().value();
                   });
  ASSERT_NE(icon_update, full_state.end());
  ASSERT_TRUE((*icon_update)->color.has_value());

  // Verify that `color_utils::BlendForMinContrast()` automatically adjusted
  // the icon color so it is no longer identical to `SK_ColorBLUE`, ensuring
  // the contrast against the toolbar background meets or exceeds the 3.0:1
  // threshold.
  const SkColor actual_color = (*icon_update)->color.value();
  EXPECT_NE(actual_color, SK_ColorBLUE);
  EXPECT_GE(color_utils::GetContrastRatio(actual_color, SK_ColorBLUE),
            color_utils::kMinimumVisibleContrastRatio);
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest,
                       UnstarredPageActionIconColorUpdatesOnThemeChange) {
  // Pin location-icon ColorIds across theme changes so `UpdateLhsChipsState()`
  // reuses its existing `IconHandleId` and does not mask missing `IconTable`
  // flushes when only logical-ColorId icons (`kColorOmniboxActionIcon`) change.
  ui::ColorProviderManager::Get().AppendColorProviderInitializer(
      base::BindRepeating(
          [](ui::ColorProvider* provider, const ui::ColorProviderKey& key) {
            ui::ColorMixer& mixer = provider->AddMixer();
            mixer[kColorOmniboxIconBackground] = {SK_ColorWHITE};
            mixer[kColorOmniboxText] = {SK_ColorBLACK};
            if (key.user_color == SK_ColorMAGENTA) {
              mixer[kColorOmniboxActionIcon] = {SK_ColorMAGENTA};
            }
          }));
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser_widget()
      ->SetUserColorOverride(SK_ColorBLUE);

  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  WaitForInitialWebUIToolbar(browser());

  constexpr int kBookmarkMojomId = std::to_underlying(
      toolbar_ui_api::mojom::PageActionId::kActionBookmarkThisTab);
  const std::string get_bookmark_icon_color_script = content::JsReplace(
      R"(
      (async () => {
        const app = document.querySelector('toolbar-app');
        if (app?.updateComplete) {
          await app.updateComplete;
        }
        const locationBar = app?.shadowRoot?.querySelector('location-bar');
        if (locationBar?.updateComplete) {
          await locationBar.updateComplete;
        }
        const pageActions =
            locationBar?.shadowRoot?.querySelector('page-action-icons');
        if (pageActions?.updateComplete) {
          await pageActions.updateComplete;
        }
        const bookmarkIcon = Array.from(
            pageActions?.shadowRoot?.querySelectorAll('page-action-icon') || []
        ).find(icon => icon.state?.pageActionId === $1);
        if (bookmarkIcon?.updateComplete) {
          await bookmarkIcon.updateComplete;
        }
        const iconFromTable =
            bookmarkIcon?.shadowRoot?.querySelector('icon-from-table');
        if (iconFromTable?.updateComplete) {
          await iconFromTable.updateComplete;
        }
        const container =
            iconFromTable?.shadowRoot?.querySelector('#container');
        return container ? getComputedStyle(container).color : '';
      })()
  )",
      kBookmarkMojomId);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !content::EvalJs(GetWebUIToolbarWebContents(),
                            get_bookmark_icon_color_script)
                .ExtractString()
                .empty();
  }));
  ASSERT_NE("rgb(255, 0, 255)", content::EvalJs(GetWebUIToolbarWebContents(),
                                                get_bookmark_icon_color_script)
                                    .ExtractString());

  // Trigger a real Widget theme change (`ColorProviderKey::user_color` changes
  // from `SK_ColorBLUE` to `SK_ColorMAGENTA`).
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser_widget()
      ->SetUserColorOverride(SK_ColorMAGENTA);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(),
                           get_bookmark_icon_color_script)
               .ExtractString() == "rgb(255, 0, 255)";
  }));
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest,
                       ContentSettingIconNoReanimateOnBookmarkClick) {
  WaitForInitialWebUIToolbar(browser());
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(web_contents);
  auto* controller = page_actions::PageActionController::From(tab);
  actions::ActionItem* action_item = actions::ActionManager::Get().FindAction(
      kActionBookmarkThisTab,
      BrowserActions::From(browser())->root_action_item());
  if (action_item) {
    action_item->SetVisible(true);
    action_item->SetEnabled(true);
    if (action_item->GetImage().IsEmpty()) {
      action_item->SetImage(
          ui::ImageModel::FromVectorIcon(vector_icons::kFeedbackIcon));
    }
  }
  controller->Show(kActionBookmarkThisTab);
  GetLocationBar()->Update(web_contents);

  // Block popups on active WebContents to trigger the content setting icon.
  auto* content_settings =
      content_settings::PageSpecificContentSettings::GetForFrame(
          web_contents->GetPrimaryMainFrame());
  content_settings->OnContentBlocked(ContentSettingsType::POPUPS);

  // Wait until the popup icon is animating.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(),
                           kCheckContentSettingIconShowingLabelScript)
        .ExtractBool();
  }));

  auto* location_bar = static_cast<WebUILocationBar*>(GetLocationBar());
  auto* model = location_bar->content_setting_image_control().GetModel(
      toolbar_ui_api::mojom::ContentSettingImageType::kPopups);
  ASSERT_TRUE(model);
  EXPECT_FALSE(model->ShouldRunAnimation(web_contents));

  // Click the bookmark star button in WebUI.
  const int kBookmarkMojomId = std::to_underlying(
      webui_toolbar::ActionIdToMojomPageActionId(kActionBookmarkThisTab));
  const std::string kClickBookmarkScript = content::JsReplace(R"(
      (() => {
        const bookmarkIcon = Array.from(
          document.querySelector('toolbar-app')?.
            shadowRoot?.querySelector('location-bar')?.
            shadowRoot?.querySelector('page-action-icons')?.
            shadowRoot?.querySelectorAll('page-action-icon') || []
        ).find(icon => icon.state && icon.state.pageActionId === $1);
        if (!bookmarkIcon) {
          return false;
        }
        bookmarkIcon.$$.button.click();
        return true;
      })()
  )",
                                                              kBookmarkMojomId);

  // Run this in a loop since the button may not be loaded yet.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(), kClickBookmarkScript)
        .ExtractBool();
  }));

  const std::string kCheckBookmarkedScript = content::JsReplace(
      R"(
      (() => {
        const bookmarkIcon = Array.from(
          document.querySelector('toolbar-app')?.
            shadowRoot?.querySelector('location-bar')?.
            shadowRoot?.querySelector('page-action-icons')?.
            shadowRoot?.querySelectorAll('page-action-icon') || []
        ).find(icon => icon.state && icon.state.pageActionId === $1);
        return bookmarkIcon &&
               bookmarkIcon.state.tooltipText === $2;
      })()
  )",
      kBookmarkMojomId, l10n_util::GetStringUTF8(IDS_TOOLTIP_STARRED));

  // Wait for the bookmark star to be marked bookmarked in WebUI.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(), kCheckBookmarkedScript)
        .ExtractBool();
  }));

  GetLocationBar()->Update(web_contents);

  // Verify that icons exist and are NOT reanimating.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(),
                           kCheckHasContentSettingIconScript)
        .ExtractBool();
  }));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !content::EvalJs(GetWebUIToolbarWebContents(),
                            kCheckContentSettingIconShowingLabelScript)
                .ExtractBool();
  }));

  BookmarkBubbleView::Hide();
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest,
                       ContentSettingIconNoReanimateOnGeolocationBlocked) {
  WaitForInitialWebUIToolbar(browser());
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Block popups on active WebContents to trigger the popup icon animation.
  auto* content_settings =
      content_settings::PageSpecificContentSettings::GetForFrame(
          web_contents->GetPrimaryMainFrame());
  content_settings->OnContentBlocked(ContentSettingsType::POPUPS);

  // Wait until the popup icon is animating.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(),
                           kCheckContentSettingIconShowingLabelScript)
        .ExtractBool();
  }));

  // While the popup icon is animating, block geolocation so a second content
  // setting icon appears (sending a state update where kPopups now has
  // should_run_animation=false).
  content_settings->OnContentBlocked(ContentSettingsType::GEOLOCATION);

  constexpr char kCheckTwoContentSettingIconsScript[] = R"(
      (() => {
        const icons = Array.from(
          document.querySelector('toolbar-app')?.
            shadowRoot?.querySelector('location-bar')?.
            shadowRoot?.querySelector('content-settings-icons')?.
            shadowRoot?.querySelectorAll('content-setting-icon') || []
        );
        return icons.length === 2;
      })()
  )";
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(),
                           kCheckTwoContentSettingIconsScript)
        .ExtractBool();
  }));

  // Verify that the geolocation state update did NOT prematurely abort the
  // in-progress popup label animation.
  EXPECT_TRUE(content::EvalJs(GetWebUIToolbarWebContents(),
                              kCheckContentSettingIconShowingLabelScript)
                  .ExtractBool());

  // Wait for the popup animation to finish collapsing.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !content::EvalJs(GetWebUIToolbarWebContents(),
                            kCheckContentSettingIconShowingLabelScript)
                .ExtractBool();
  }));

  // Trigger another geolocation state update and verify the popup icon does not
  // reanimate.
  content_settings->OnContentAllowed(ContentSettingsType::GEOLOCATION);
  GetLocationBar()->Update(web_contents);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(),
                           kCheckTwoContentSettingIconsScript)
        .ExtractBool();
  }));
  EXPECT_FALSE(content::EvalJs(GetWebUIToolbarWebContents(),
                               kCheckContentSettingIconShowingLabelScript)
                   .ExtractBool());
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest,
                       ContentSettingIconNoReanimateOnTabSwitch) {
  WaitForInitialWebUIToolbar(browser());
  content::WebContents* web_contents1 =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Block popups on active WebContents (tab 0) to trigger the content setting
  // icon.
  auto* content_settings =
      content_settings::PageSpecificContentSettings::GetForFrame(
          web_contents1->GetPrimaryMainFrame());
  content_settings->OnContentBlocked(ContentSettingsType::POPUPS);

  // Wait until the popup icon is animating.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(),
                           kCheckContentSettingIconShowingLabelScript)
        .ExtractBool();
  }));

  auto* location_bar = static_cast<WebUILocationBar*>(GetLocationBar());
  auto* model = location_bar->content_setting_image_control().GetModel(
      toolbar_ui_api::mojom::ContentSettingImageType::kPopups);
  ASSERT_TRUE(model);
  EXPECT_FALSE(model->ShouldRunAnimation(web_contents1));

  // Open a new tab (tab 1) and activate it.
  chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), /*index=*/1,
                   /*foreground=*/true);
  content::WebContents* web_contents2 =
      browser()->GetTabStripModel()->GetActiveWebContents();
  EXPECT_NE(web_contents1, web_contents2);
  GetLocationBar()->Update(web_contents2);

  // Switch back to tab 0.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  GetLocationBar()->Update(web_contents1);

  // Wait until icons are present again for tab 0.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(),
                           kCheckHasContentSettingIconScript)
        .ExtractBool();
  }));

  // Verify that icons exist and are NOT reanimating.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !content::EvalJs(GetWebUIToolbarWebContents(),
                            kCheckContentSettingIconShowingLabelScript)
                .ExtractBool();
  }));
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest, MiddleClickPasteAndGo) {
  if (!ui::Clipboard::IsMiddleClickPasteEnabled() ||
      !ui::Clipboard::IsSupportedClipboardBuffer(
          ui::ClipboardBuffer::kSelection)) {
    return;
  }

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL paste_url = embedded_test_server()->GetURL("/title1.html");

  // Set some text in the selection clipboard.
  const std::u16string kPasteText = base::UTF8ToUTF16(paste_url.spec());
  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kSelection);
    writer.WriteText(kPasteText);
  }

  // Set up an observer to wait for the navigation.
  content::TestNavigationObserver observer(
      browser()->tab_strip_model()->GetActiveWebContents());

  // Wait until the WebUI is loaded.
  WaitForInitialWebUIToolbar(browser());

  // Simulate a middle-click on the location icon in WebUI.
  constexpr char kSimulateMiddleClickScript[] = R"(
      (() => {
        const locationIcon = document.querySelector('toolbar-app')?.
            shadowRoot?.querySelector('location-bar')?.
            shadowRoot?.querySelector('location-icon');
        const container = locationIcon?.shadowRoot?.querySelector('#button');
        if (!container) {
          return false;
        }

        // Native middle-click uses pointer events.
        const eventInit = {
          button: 1,
          buttons: 4,
          bubbles: true,
          composed: true,
          cancelable: true
        };
        container.dispatchEvent(new PointerEvent('pointerdown', eventInit));
        return true;
      })()
  )";

  EXPECT_TRUE(
      content::EvalJs(GetWebUIToolbarWebContents(), kSimulateMiddleClickScript)
          .ExtractBool());

  // Wait for the navigation to finish.
  observer.Wait();

  EXPECT_EQ(paste_url, browser()
                           ->tab_strip_model()
                           ->GetActiveWebContents()
                           ->GetLastCommittedURL());
}

class ObservingTestClipboard : public ui::TestClipboard {
 public:
  int read_text_count() const { return read_text_count_; }

  // ui::TestClipboard:
  void ReadText(ui::ClipboardBuffer buffer,
                const std::optional<ui::DataTransferEndpoint>& data_dst,
                ReadTextCallback callback) const override {
    ui::TestClipboard::ReadText(buffer, data_dst, std::move(callback));
    ++read_text_count_;
  }

 private:
  mutable int read_text_count_ = 0;
};

struct BlockedClipboardUrlTestCase {
  std::string_view test_name;
  std::u16string_view clipboard_text;
};

class WebUILocationBarBlockedClipboardUrlBrowserTest
    : public WebUILocationBarBrowserTest,
      public testing::WithParamInterface<BlockedClipboardUrlTestCase> {
 public:
  void SetUpOnMainThread() override {
    WebUILocationBarBrowserTest::SetUpOnMainThread();
    ui::Clipboard::DestroyClipboardForCurrentThread();
    auto clipboard = std::make_unique<ObservingTestClipboard>();
    clipboard_ = clipboard.get();
    ui::Clipboard::SetClipboardForCurrentThread(std::move(clipboard));
  }

  void TearDownOnMainThread() override {
    clipboard_ = nullptr;
    ui::Clipboard::DestroyClipboardForCurrentThread();
    WebUILocationBarBrowserTest::TearDownOnMainThread();
  }

 protected:
  raw_ptr<ObservingTestClipboard> clipboard_ = nullptr;
};

// Tests that non-HTTP(S) schemes (including web-safe schemes such as
// filesystem:, blob:, data:, chrome-extension:, and ws:) are not allowed to be
// opened from middle clicks.
IN_PROC_BROWSER_TEST_P(WebUILocationBarBlockedClipboardUrlBrowserTest,
                       MiddleClickPasteAndGoBlocksUnsafeScheme) {
  if (!ui::Clipboard::IsMiddleClickPasteEnabled() ||
      !ui::Clipboard::IsSupportedClipboardBuffer(
          ui::ClipboardBuffer::kSelection)) {
    return;
  }

  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL start_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), start_url));

  WaitForInitialWebUIToolbar(browser());

  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kSelection);
    writer.WriteText(GetParam().clipboard_text);
  }

  constexpr char kSimulateMiddleClickScript[] = R"(
      (() => {
        const locationIcon = document.querySelector('toolbar-app')?.
            shadowRoot?.querySelector('location-bar')?.
            shadowRoot?.querySelector('location-icon');
        const container = locationIcon?.shadowRoot?.querySelector('#button');
        if (!container) {
          return false;
        }

        const eventInit = {
          button: 1,
          buttons: 4,
          bubbles: true,
          composed: true,
          cancelable: true
        };
        container.dispatchEvent(new PointerEvent('pointerdown', eventInit));
        return true;
      })()
  )";

  const int initial_read_count = clipboard_->read_text_count();
  EXPECT_TRUE(
      content::EvalJs(GetWebUIToolbarWebContents(), kSimulateMiddleClickScript)
          .ExtractBool());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return clipboard_->read_text_count() == initial_read_count + 1;
  }));

  content::WebContents* const web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  EXPECT_EQ(nullptr, web_contents->GetController().GetPendingEntry());
  EXPECT_EQ(start_url, web_contents->GetVisibleURL());
  EXPECT_EQ(start_url, web_contents->GetLastCommittedURL());
}

INSTANTIATE_TEST_SUITE_P(
    ,
    WebUILocationBarBlockedClipboardUrlBrowserTest,
    testing::Values(
        BlockedClipboardUrlTestCase{"File", u"file:///etc/passwd"},
        BlockedClipboardUrlTestCase{"ChromeUI", u"chrome://version"},
        BlockedClipboardUrlTestCase{"ChromeUntrusted",
                                    u"chrome-untrusted://terminal"},
        BlockedClipboardUrlTestCase{
            "ChromeExtension",
            u"chrome-extension://aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/"
            u"manifest.json"},
        BlockedClipboardUrlTestCase{
            "ChromeSearch", u"chrome-search://local-ntp/local-ntp.html"},
        BlockedClipboardUrlTestCase{
            "Filesystem", u"filesystem:http://127.0.0.1/temporary/test.html"},
        BlockedClipboardUrlTestCase{
            "Blob",
            u"blob:http://127.0.0.1/550e8400-e29b-41d4-a716-446655440000"},
        BlockedClipboardUrlTestCase{"Data", u"data:text/html,<h1>hi</h1>"},
        BlockedClipboardUrlTestCase{
            "JavascriptFilesystem",
            u"javascript:filesystem:http://127.0.0.1/temporary/test.html"},
        BlockedClipboardUrlTestCase{"JavascriptEmpty", u"javascript:"},
        BlockedClipboardUrlTestCase{"AboutBlank", u"about:blank"},
        BlockedClipboardUrlTestCase{
            "ViewSource", u"view-source:http://127.0.0.1/title1.html"},
        BlockedClipboardUrlTestCase{"Ws", u"ws://127.0.0.1/socket"},
        BlockedClipboardUrlTestCase{"Wss", u"wss://127.0.0.1/socket"},
        BlockedClipboardUrlTestCase{
            "DevTools", u"devtools://devtools/bundled/inspector.html"},
        BlockedClipboardUrlTestCase{"Whitespace", u"   "}),
    [](const testing::TestParamInfo<BlockedClipboardUrlTestCase>& info) {
      return std::string(info.param.test_name);
    });

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest,
                       PageActionBookmarkBubbleHighlight) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  auto* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model);
  bookmark_model->AddNewURL(bookmark_model->other_node(), 0, u"Title", url);

  WaitForInitialWebUIToolbar(browser());
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  auto* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* bookmark_controller = BookmarkPageActionController::From(tab);
  ASSERT_TRUE(bookmark_controller);
  bookmark_controller->URLStarredChanged(
      web_contents, /*starred=*/true, /*is_bookmark_added_or_removed=*/false);
  GetLocationBar()->Update(web_contents);

  constexpr int kBookmarkMojomId = std::to_underlying(
      toolbar_ui_api::mojom::PageActionId::kActionBookmarkThisTab);

  const std::string check_bookmark_exists_script =
      content::JsReplace(R"(
      (() => {
        const pageActions = Array.from(
          document.querySelector('toolbar-app')?.
            shadowRoot?.querySelector('location-bar')?.
            shadowRoot?.querySelector('page-action-icons')?.
            shadowRoot?.querySelectorAll('page-action-icon') || []
        );
        return pageActions.some(
          icon => icon.state.pageActionId === $1);
      })()
  )",
                         kBookmarkMojomId);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(),
                           check_bookmark_exists_script)
        .ExtractBool();
  }));

  const std::string check_bookmark_is_menu_open_script =
      content::JsReplace(R"(
      (() => {
        const pageActions = Array.from(
          document.querySelector('toolbar-app')?.
            shadowRoot?.querySelector('location-bar')?.
            shadowRoot?.querySelector('page-action-icons')?.
            shadowRoot?.querySelectorAll('page-action-icon') || []
        );
        const bookmarkIcon = pageActions.find(
          icon => icon.state && icon.state.pageActionId === $1);
        if (!bookmarkIcon) {
          return false;
        }
        return bookmarkIcon.$$.button.hasAttribute('is-menu-open');
      })()
  )",
                         kBookmarkMojomId);

  EXPECT_FALSE(content::EvalJs(GetWebUIToolbarWebContents(),
                               check_bookmark_is_menu_open_script)
                   .ExtractBool());

  // Show bookmark bubble.
  BrowserView::GetBrowserViewForBrowser(browser())->ShowBookmarkBubble(
      url, /*already_bookmarked=*/true);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(),
                           check_bookmark_is_menu_open_script)
               .ExtractBool() == true;
  }));
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest,
                       PageActionFindBarHighlight) {
  WaitForInitialWebUIToolbar(browser());

  const int find_mojom_id =
      std::to_underlying(toolbar_ui_api::mojom::PageActionId::kActionFind);

  const std::string check_find_is_menu_open_script =
      content::JsReplace(R"(
      (() => {
        const pageActions = Array.from(
          document.querySelector('toolbar-app')?.
            shadowRoot?.querySelector('location-bar')?.
            shadowRoot?.querySelector('page-action-icons')?.
            shadowRoot?.querySelectorAll('page-action-icon') || []
        );
        const findIcon = pageActions.find(
          icon => icon.state && icon.state.pageActionId === $1);
        if (!findIcon) {
          return false;
        }
        return findIcon.$$.button.hasAttribute('is-menu-open');
      })()
  )",
                         find_mojom_id);

  EXPECT_FALSE(content::EvalJs(GetWebUIToolbarWebContents(),
                               check_find_is_menu_open_script)
                   .ExtractBool());

  // Show find bar.
  auto* find_bar_controller = FindBarController::From(browser());
  find_bar_controller->Show();

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(),
                           check_find_is_menu_open_script)
               .ExtractBool() == true;
  }));

  // Hide find bar.
  find_bar_controller->EndFindSession(find_in_page::SelectionAction::kKeep,
                                      find_in_page::ResultAction::kKeep);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(),
                           check_find_is_menu_open_script)
               .ExtractBool() == false;
  }));
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest,
                       ContentSettingAndPageActionIconTouchPadding) {
  WaitForInitialWebUIToolbar(browser());
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  auto* content_settings =
      content_settings::PageSpecificContentSettings::GetForFrame(
          web_contents->GetPrimaryMainFrame());
  content_settings->OnContentBlocked(ContentSettingsType::IMAGES);
  content_settings->OnContentBlocked(ContentSettingsType::JAVASCRIPT);

  tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(web_contents);
  auto* page_action_controller = page_actions::PageActionController::From(tab);
  for (actions::ActionId action_id :
       {kActionShowTranslate, kActionBookmarkThisTab}) {
    actions::ActionItem* action_item = actions::ActionManager::Get().FindAction(
        action_id, BrowserActions::From(browser())->root_action_item());
    ASSERT_TRUE(action_item);
    action_item->SetVisible(true);
    action_item->SetEnabled(true);
    if (action_item->GetImage().IsEmpty()) {
      action_item->SetImage(
          ui::ImageModel::FromVectorIcon(vector_icons::kFeedbackIcon));
    }
    page_action_controller->Show(action_id);
  }
  GetLocationBar()->Update(web_contents);

  auto verify_icon_geometry = [&](int expected_width, int expected_height,
                                  int expected_gap) {
    const std::string check_geometry_script = content::JsReplace(
        R"(
        (() => {
          const locationBar = document.querySelector('toolbar-app')
              ?.shadowRoot?.querySelector('location-bar');
          if (!locationBar) {
            return false;
          }
          const csIcons = Array.from(
              locationBar.shadowRoot?.querySelector('content-settings-icons')
                  ?.shadowRoot?.querySelectorAll('content-setting-icon') || []);
          const paIcons = Array.from(
              locationBar.shadowRoot?.querySelector('page-action-icons')
                  ?.shadowRoot?.querySelectorAll('page-action-icon') || [])
              .filter(icon => !icon.hasAttribute('is-aim') &&
                              !icon.$$.button.hasAttribute('has-label'));
          if (csIcons.length < 2 || paIcons.length < 2) {
            return false;
          }
          const csRect0 = csIcons[0].getBoundingClientRect();
          const csRect1 = csIcons[1].getBoundingClientRect();
          const paRect0 = paIcons[0].getBoundingClientRect();
          const paRect1 = paIcons[1].getBoundingClientRect();
          return Math.round(csRect0.width) === $1 &&
                 Math.round(csRect0.height) === $2 &&
                 Math.round(csRect1.width) === $1 &&
                 Math.round(csRect1.height) === $2 &&
                 Math.round(csRect1.left - csRect0.right) === $3 &&
                 Math.round(paRect0.width) === $1 &&
                 Math.round(paRect0.height) === $2 &&
                 Math.round(paRect1.width) === $1 &&
                 Math.round(paRect1.height) === $2 &&
                 Math.round(paRect1.left - paRect0.right) === $3;
        })()
        )",
        expected_width, expected_height, expected_gap);
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return content::EvalJs(GetWebUIToolbarWebContents(),
                             check_geometry_script)
          .ExtractBool();
    }));
  };

  verify_icon_geometry(/*expected_width=*/24, /*expected_height=*/24,
                       /*expected_gap=*/8);

  {
    ui::TouchUiController::TouchUiScoperForTesting touch_ui_scoper(true);
    verify_icon_geometry(/*expected_width=*/40, /*expected_height=*/30,
                         /*expected_gap=*/8);
  }

  verify_icon_geometry(/*expected_width=*/24, /*expected_height=*/24,
                       /*expected_gap=*/8);
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest,
                       PageActionHideResetsChipShowingState) {
  const actions::ActionId action_id = kActionShowTranslate;
  page_actions::PageActionObserver observer(action_id);
  ShownPageAction shown =
      ShowPageActionWithChip(action_id, u"Translate", &observer);
  ASSERT_TRUE(shown.controller && shown.model);

  const int translate_mojom_id =
      std::to_underlying(webui_toolbar::ActionIdToMojomPageActionId(action_id));
  const std::string check_icon_mounted_script = content::JsReplace(
      R"(
      (() => {
        const icons = Array.from(
          document.querySelector('toolbar-app')?.
            shadowRoot?.querySelector('location-bar')?.
            shadowRoot?.querySelector('page-action-icons')?.
            shadowRoot?.querySelectorAll('page-action-icon') || []
        );
        return icons.some(icon => icon.state && icon.state.pageActionId === $1);
      })()
      )",
      translate_mojom_id);

  // Hide the page action: `<page-action-icon>` unmounts without sending a false
  // Mojo IPC, and `WebUIPageActionControl` clears `PageActionModel`'s chip
  // state.
  shown.controller->Hide(action_id);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !shown.model->IsChipShowing(); }));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !content::EvalJs(GetWebUIToolbarWebContents(),
                            check_icon_mounted_script)
                .ExtractBool();
  }));

  // Re-showing without a suggestion chip immediately reports `chip_showing ==
  // false` to observers without waiting for a WebUI round-trip, and renders
  // the icon collapsed in WebUI.
  shown.controller->HideSuggestionChip(action_id);
  shown.controller->Show(action_id);
  EXPECT_TRUE(shown.model->GetVisible());
  EXPECT_FALSE(shown.model->IsChipShowing());
  EXPECT_TRUE(observer.GetCurrentPageActionState().showing);
  EXPECT_FALSE(observer.GetCurrentPageActionState().chip_showing);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(),
                           check_icon_mounted_script)
        .ExtractBool();
  }));
  const std::string check_chip_label_script = content::JsReplace(
      R"(
      (() => {
        const icons = Array.from(
          document.querySelector('toolbar-app')?.
            shadowRoot?.querySelector('location-bar')?.
            shadowRoot?.querySelector('page-action-icons')?.
            shadowRoot?.querySelectorAll('page-action-icon') || []
        );
        const icon = icons.find(i => i.state && i.state.pageActionId === $1);
        return Boolean(icon?.shadowRoot?.querySelector('#button')
                           ?.hasAttribute('has-label'));
      })()
      )",
      translate_mojom_id);
  EXPECT_FALSE(
      content::EvalJs(GetWebUIToolbarWebContents(), check_chip_label_script)
          .ExtractBool());
}

IN_PROC_BROWSER_TEST_F(WebUILocationBarBrowserTest,
                       PageActionHideThenReshowWithChipResyncsState) {
  const actions::ActionId action_id = kActionShowTranslate;
  page_actions::PageActionObserver observer(action_id);
  ShownPageAction shown =
      ShowPageActionWithChip(action_id, u"Translate", &observer);
  ASSERT_TRUE(shown.controller && shown.model);

  // Wait for the browser's deferred hide reset to clear `IsChipShowing()` (as
  // soon as the browser UI thread idles, without waiting for renderer unmount),
  // then immediately re-show with a suggestion chip. Even if the renderer
  // coalesces the transient hide so `<page-action-icon>` stays mounted, the
  // incremented `visibility_token` re-syncs `chip_showing`.
  shown.controller->Hide(action_id);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !shown.model->IsChipShowing(); }));

  shown.controller->Show(action_id);
  shown.controller->ShowSuggestionChip(action_id);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return observer.GetCurrentPageActionState().chip_showing; }));
  EXPECT_TRUE(shown.model->IsChipShowing());

  const int translate_mojom_id =
      std::to_underlying(webui_toolbar::ActionIdToMojomPageActionId(action_id));
  const std::string check_reshown_dom_script = content::JsReplace(
      R"(
      (() => {
        const icons = Array.from(
          document.querySelector('toolbar-app')?.
            shadowRoot?.querySelector('location-bar')?.
            shadowRoot?.querySelector('page-action-icons')?.
            shadowRoot?.querySelectorAll('page-action-icon') || []
        );
        const icon = icons.find(i => i.state && i.state.pageActionId === $1);
        return Boolean(
            icon && (icon.state.visibilityToken ?? 0) >= 1 &&
            icon.shadowRoot?.
              querySelector('#button')?.hasAttribute('has-label'));
      })()
      )",
      translate_mojom_id);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(),
                           check_reshown_dom_script)
        .ExtractBool();
  }));
}

#if BUILDFLAG(IS_MAC)
class WebUILocationBarAppShimBrowserTest : public WebUILocationBarBrowserTest {
 public:
  WebUILocationBarAppShimBrowserTest() {
    app_shim_feature_list_.InitAndEnableFeature(
        features::kAppShimNotificationAttribution);
  }

  void SetSystemNotificationPermissionStatus(
      const webapps::AppId& app_id,
      mac_notifications::mojom::PermissionStatus status) {
    AppShimHost* app_shim_host =
        apps::AppShimManager::Get()->FindOrCreateHostForTesting(
            browser()->GetProfile(), app_id);
    ASSERT_TRUE(app_shim_host);
    app_shim_host->SetNotificationPermissionStatusForTesting(status);
  }

 private:
  base::test::ScopedFeatureList app_shim_feature_list_;
  web_app::OsIntegrationTestOverrideBlockingRegistration faked_os_integration_;
};

IN_PROC_BROWSER_TEST_F(WebUILocationBarAppShimBrowserTest,
                       RefreshesContentSettingIconsOnAppShimChanged) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL app_url = embedded_test_server()->GetURL("/title1.html");
  const webapps::AppId app_id = web_app::test::InstallDummyWebApp(
      browser()->GetProfile(), "Test App", app_url);
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(app_url, app_url,
                                      ContentSettingsType::NOTIFICATIONS,
                                      CONTENT_SETTING_ALLOW);
  SetSystemNotificationPermissionStatus(
      app_id, mac_notifications::mojom::PermissionStatus::kGranted);

  WaitForInitialWebUIToolbar(browser());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetLocationBar()->GetAnchorOrNull(); }));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), app_url));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content_settings::PageSpecificContentSettings::GetForFrame(
      web_contents->GetPrimaryMainFrame())
      ->OnContentAllowed(ContentSettingsType::NOTIFICATIONS);

  WebUIContentSettingImageControl& control =
      GetWebUIToolbarWebView()
          ->GetLocationBar()
          ->content_setting_image_control();
  ContentSettingImageModel* notification_model =
      control.GetModel(ContentSettingImageModel::ImageType::kNotifications);
  ASSERT_TRUE(notification_model);
  EXPECT_FALSE(notification_model->is_visible());

  // Changes to an unrelated app should not show the notification icon.
  SetSystemNotificationPermissionStatus(
      "unrelated-app-id", mac_notifications::mojom::PermissionStatus::kDenied);
  EXPECT_FALSE(notification_model->is_visible());

  // Denying OS notification permission for the active tab's app should refresh
  // the WebUI location bar automatically without a manual Update().
  SetSystemNotificationPermissionStatus(
      app_id, mac_notifications::mojom::PermissionStatus::kDenied);
  EXPECT_TRUE(notification_model->is_visible());
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIToolbarWebContents(),
                           kCheckHasContentSettingIconScript)
        .ExtractBool();
  }));

  // Open the notification bubble and verify that restoring OS permission both
  // hides the icon and closes the bubble automatically.
  {
    base::RunLoop run_loop;
    control.ShowContentSettingsBubble(
        ContentSettingImageModel::ImageType::kNotifications,
        /*is_pointer_interaction=*/false,
        base::BindLambdaForTesting(
            [&](base::expected<std::monostate, mojo_base::mojom::ErrorPtr>
                    result) {
              EXPECT_TRUE(result.has_value());
              run_loop.Quit();
            }));
    run_loop.Run();
  }
  EXPECT_TRUE(control.IsBubbleShowing());

  SetSystemNotificationPermissionStatus(
      app_id, mac_notifications::mojom::PermissionStatus::kGranted);
  EXPECT_FALSE(notification_model->is_visible());
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !control.IsBubbleShowing(); }));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !content::EvalJs(GetWebUIToolbarWebContents(),
                            kCheckHasContentSettingIconScript)
                .ExtractBool();
  }));

  web_app::test::UninstallWebApp(browser()->GetProfile(), app_id);
}
#endif  // BUILDFLAG(IS_MAC)

}  // namespace
