// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_webui.h"

#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/with_feature_override.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_scheme_classifier.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/test/theme_service_changed_waiter.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_tab_helper.h"
#include "chrome/browser/ui/permission_bubble/permission_prompt.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/location_bar/webui_location_bar.h"
#include "chrome/browser/ui/views/omnibox/full_webui_omnibox_frame.h"
#include "chrome/browser/ui/views/omnibox/omnibox_full_popup_webui_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_full_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_host.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/views/omnibox/rounded_omnibox_results_frame.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_handler.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/searchbox/webui_omnibox_handler.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/permissions/permission_request_manager_test_api.h"
#include "components/omnibox/browser/aim_eligibility_service_features.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_result.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/omnibox/browser/omnibox_triggered_feature_service.h"
#include "components/permissions/embedded_permission_prompt_flow_model.h"
#include "components/permissions/test/mock_permission_request.h"
#include "components/prefs/pref_service.h"
#if BUILDFLAG(IS_MAC)
#include "components/viz/common/features.h"
#endif
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/metrics_proto/omnibox_focus_type.pb.h"
#include "ui/base/interaction/expect_call_in_scope.h"
#include "ui/native_theme/mock_os_settings_provider.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_LINUX)
#include "ui/linux/linux_ui.h"
#include "ui/linux/linux_ui_getter.h"
#endif

// ChromeOS environment doesn't instantiate the NewWebUI<OmniboxPopupUI>
// in the factory's GetWebUIFactoryFunction, so these don't work there yet.
// Also avoid burdening test bots on mobile platforms where webui omnibox
// isn't ready and the platform-specific views implementation is in scope.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

// Base class for omnibox browser and ui tests.
class OmniboxPopupViewWebUITest : public InProcessBrowserTest {
 public:
  OmniboxPopupViewWebUITest();
  ~OmniboxPopupViewWebUITest() override;
  OmniboxPopupViewWebUITest(const OmniboxPopupViewWebUITest&) = delete;
  OmniboxPopupViewWebUITest& operator=(const OmniboxPopupViewWebUITest&) =
      delete;

  // Helper to wait for theme changes. The wait is triggered when an instance of
  // this class goes out of scope.
  class ThemeChangeWaiter {
   public:
    explicit ThemeChangeWaiter(ThemeService* theme_service)
        : waiter_(theme_service) {}
    ThemeChangeWaiter(const ThemeChangeWaiter&) = delete;
    ThemeChangeWaiter& operator=(const ThemeChangeWaiter&) = delete;
    ~ThemeChangeWaiter();

   private:
    test::ThemeServiceChangedWaiter waiter_;
  };

  void CreatePopupForTestQuery();

  LocationBar* location_bar() {
    auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
    return browser_view->GetLocationBar();
  }
  LocationBarView* location_bar_view() {
    auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
    return browser_view->toolbar()->location_bar_view();
  }
  // Returns the presenter of whichever location bar the browser has.
  OmniboxPopupPresenterBase* presenter() {
    if (LocationBarView* view = location_bar_view()) {
      return view->GetOmniboxPopupPresenterForTesting();
    }
    return static_cast<WebUILocationBar*>(location_bar())
        ->GetOmniboxPopupPresenterForTesting();
  }
  // Returns the popup's widget, or null while the popup has no content.
  views::Widget* popup_widget() {
    OmniboxPopupHost* host =
        location_bar()->GetOmniboxPopupView()->popup_host();
    OmniboxPopupWebUIBaseContent* content =
        host ? host->GetWebUIContent() : nullptr;
    return content ? content->GetWidget() : nullptr;
  }
  OmniboxView* omnibox_view() { return location_bar()->GetOmniboxView(); }
  OmniboxViewViews* omnibox_view_views() {
    return location_bar_view() ? location_bar_view()->omnibox_view() : nullptr;
  }
  OmniboxController* controller() {
    return location_bar()->GetOmniboxController();
  }
  OmniboxEditModel* edit_model() {
    return location_bar()->GetOmniboxController()->edit_model();
  }

  SkColor GetSelectedColor(BrowserWindowInterface* browser) {
    return BrowserView::GetBrowserViewForBrowser(browser)
        ->GetColorProvider()
        ->GetColor(kColorOmniboxResultsBackgroundSelected);
  }

  SkColor GetNormalColor(BrowserWindowInterface* browser) {
    return BrowserView::GetBrowserViewForBrowser(browser)
        ->GetColorProvider()
        ->GetColor(kColorOmniboxResultsBackground);
  }

  // Some tests relies on the light/dark variants of the result background to be
  // different. But when using the system theme on Linux, these colors will be
  // the same. Ensure we're not using the system theme, which may be
  // conditionally enabled depending on the environment.
  void UseDefaultTheme();

  OmniboxTriggeredFeatureService* triggered_feature_service() {
    return &triggered_feature_service_;
  }

  void SetUp() override;

 private:
  OmniboxTriggeredFeatureService triggered_feature_service_;
  base::test::ScopedFeatureList feature_list_;
};

OmniboxPopupViewWebUITest::OmniboxPopupViewWebUITest() {
  feature_list_.InitAndEnableFeature(omnibox::internal::kWebUIOmniboxPopup);
}
OmniboxPopupViewWebUITest::~OmniboxPopupViewWebUITest() = default;

OmniboxPopupViewWebUITest::ThemeChangeWaiter::~ThemeChangeWaiter() {
  waiter_.WaitForThemeChanged();
  // Theme changes propagate asynchronously in DesktopWindowTreeHostX11::
  // FrameTypeChanged(), so ensure all tasks are consumed.
  base::RunLoop(base::RunLoop::Type::kNestableTasksAllowed).Run();
}

void OmniboxPopupViewWebUITest::CreatePopupForTestQuery() {
  auto* autocomplete_controller = controller()->autocomplete_controller();
  EXPECT_TRUE(autocomplete_controller->result().empty());
  EXPECT_FALSE(controller()->IsPopupOpen());

  // Verify that the popup state manager callback is called when popup opens.
  UNCALLED_MOCK_CALLBACK(
      base::RepeatingCallback<void(OmniboxPopupState, OmniboxPopupState)>,
      popup_callback);
  const auto subscription =
      controller()->popup_state_manager()->AddPopupStateChangedCallback(
          popup_callback.Get());

  EXPECT_CALL_IN_SCOPE(
      popup_callback,
      Run(OmniboxPopupState::kNone, OmniboxPopupState::kClassic), {
        edit_model()->SetUserText(u"foo");
        AutocompleteInput input(
            u"foo", metrics::OmniboxEventProto::BLANK,
            ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
        input.set_omit_asynchronous_matches(true);
        autocomplete_controller->Start(input);

        EXPECT_FALSE(autocomplete_controller->result().empty());
        EXPECT_TRUE(controller()->IsPopupOpen());
      });
}

void OmniboxPopupViewWebUITest::UseDefaultTheme() {
#if BUILDFLAG(IS_LINUX)
  // Normally it would be sufficient to call ThemeService::UseDefaultTheme()
  // which sets the kUsesSystemTheme user pref on the browser's profile.
  // However BrowserThemeProvider::GetColorProviderColor() currently does not
  // pass an aura::Window to LinuxUI::GetNativeTheme() - which means that the
  // NativeThemeGtk instance will always be returned.
  // TODO(crbug.com/40217733): Remove this once GTK passthrough is fully
  // supported.
  ui::LinuxUiGetter::set_instance(nullptr);
  ui::NativeTheme::GetInstanceForNativeUi()->NotifyOnNativeThemeUpdated();

  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(browser()->GetProfile());
  if (!theme_service->UsingDefaultTheme()) {
    ThemeChangeWaiter wait(theme_service);
    theme_service->UseDefaultTheme();
  }
  ASSERT_TRUE(theme_service->UsingDefaultTheme());
#endif  // BUILDFLAG(IS_LINUX)
}

void OmniboxPopupViewWebUITest::SetUp() {
  InProcessBrowserTest::SetUp();
}

// Check that the location bar background (and the background of the textfield
// it contains) changes when it receives focus, and matches the popup background
// color.
IN_PROC_BROWSER_TEST_F(OmniboxPopupViewWebUITest,
                       PopupMatchesLocationBarBackground) {
  if (!location_bar_view()) {
    GTEST_SKIP() << "Not applicable when WebUILocationBar is enabled.";
  }

  // In dark mode the omnibox focused and unfocused colors are the same, which
  // makes this test fail; see comments below.
  ui::MockOsSettingsProvider os_settings_provider;  // Forces light mode.

  // Start with the Omnibox unfocused.
  omnibox_view_views()->GetFocusManager()->ClearFocus();
  const SkColor color_before_focus =
      location_bar_view()->GetBackgroundColorForTesting();
  EXPECT_EQ(color_before_focus, omnibox_view_views()->GetBackgroundColor());

  // Give the Omnibox focus and get its focused color.
  omnibox_view_views()->RequestFocus();
  const SkColor color_after_focus =
      location_bar_view()->GetBackgroundColorForTesting();

  EXPECT_EQ(color_after_focus, omnibox_view_views()->GetBackgroundColor());

  // The background is hosted in the view that contains the results area.
  CreatePopupForTestQuery();
  LocationBarView* background_host = location_bar_view();
  EXPECT_EQ(color_after_focus, background_host->GetBackgroundColorForTesting());

  omnibox_view_views()->GetFocusManager()->ClearFocus();

  // Blurring the Omnibox w/ in-progress input (e.g. "foo") should result in
  // the on-focus colors.
  EXPECT_EQ(color_after_focus,
            location_bar_view()->GetBackgroundColorForTesting());
  EXPECT_EQ(color_after_focus, omnibox_view_views()->GetBackgroundColor());
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupViewWebUITest, PopupLoadsAndAcceptsCalls) {
  auto* popup_view = static_cast<OmniboxPopupViewWebUI*>(
      location_bar()->GetOmniboxPopupView());
  popup_view->popup_host()->Show();
  popup_view->UpdatePopupAppearance();
  OmniboxPopupSelection selection(OmniboxPopupSelection::kNoMatch);
  popup_view->ProvideButtonFocusHint(0);
  popup_view->popup_host()->Hide();
}

namespace {

// Starts autocomplete for empty input on a web page. Without suggestions (e.g.
// in Incognito) this has no matches.
void StartZeroPrefixAutocomplete(OmniboxController& controller,
                                 Profile* profile) {
  AutocompleteInput input(u"", metrics::OmniboxEventProto::OTHER,
                          ChromeAutocompleteSchemeClassifier(profile));
  input.set_current_url(GURL("about:blank"));
  input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
  controller.autocomplete_controller()->Start(input);
}

}  // namespace

// Enables the AI Mode popup, which shows the "+" (add context) button below the
// popup's results.
class OmniboxPopupViewWebUIContextEntrypointTest
    : public OmniboxPopupViewWebUITest {
 public:
  OmniboxPopupViewWebUIContextEntrypointTest() {
    aim_feature_list_.InitWithFeatures(
        {omnibox::internal::kWebUIOmniboxAimPopup, omnibox::kAimEnabled},
        {omnibox::kAimServerEligibilityEnabled,
         omnibox::kAimFuseboxEligibilityCheckEnabled});
  }

  void TearDownOnMainThread() override {
    // Don't leave a popup open, or a pending show, while the browser closes.
    if (incognito_controller_) {
      incognito_controller_->StopAutocomplete(/*clear_result=*/true);
      incognito_controller_ = nullptr;
    }
    OmniboxPopupViewWebUITest::TearDownOnMainThread();
  }

 protected:
  // Opens an Incognito window, where there are no zero-prefix suggestions, and
  // starts autocomplete in it. Returns the window's omnibox controller.
  OmniboxController& StartIncognitoAutocompleteWithoutMatches() {
    BrowserWindowInterface* incognito = CreateIncognitoBrowser();
    incognito_controller_ = BrowserView::GetBrowserViewForBrowser(incognito)
                                ->GetLocationBar()
                                ->GetOmniboxController();
    StartZeroPrefixAutocomplete(*incognito_controller_,
                                incognito->GetProfile());
    EXPECT_TRUE(
        incognito_controller_->autocomplete_controller()->result().empty());
    return *incognito_controller_;
  }

 private:
  base::test::ScopedFeatureList aim_feature_list_;
  raw_ptr<OmniboxController> incognito_controller_ = nullptr;
};

IN_PROC_BROWSER_TEST_F(OmniboxPopupViewWebUIContextEntrypointTest,
                       PopupOpensWithoutMatches) {
  OmniboxController& controller = StartIncognitoAutocompleteWithoutMatches();
  EXPECT_TRUE(controller.IsPopupOpen());
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupViewWebUIContextEntrypointTest,
                       ClearingResultClosesPopupWithoutMatches) {
  OmniboxController& controller = StartIncognitoAutocompleteWithoutMatches();
  ASSERT_TRUE(controller.IsPopupOpen());

  // Clearing the result (e.g. on blur or a click outside) closes the popup.
  controller.StopAutocomplete(/*clear_result=*/true);
  EXPECT_FALSE(controller.IsPopupOpen());
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupViewWebUIContextEntrypointTest,
                       EscapeClosesPopupWithoutMatches) {
  OmniboxController& controller = StartIncognitoAutocompleteWithoutMatches();
  ASSERT_TRUE(controller.IsPopupOpen());

  EXPECT_TRUE(controller.edit_model()->OnEscapeKeyPressed());
  EXPECT_FALSE(controller.IsPopupOpen());
}

// The popup stays closed without matches if the user hid the AI Mode button,
// which also hides the "+" button.
IN_PROC_BROWSER_TEST_F(OmniboxPopupViewWebUIContextEntrypointTest,
                       PopupStaysClosedWithoutMatchesIfAiModeButtonHidden) {
  // Incognito profiles read this pref from the regular profile.
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      omnibox::kShowAiModeOmniboxButton, false);
  OmniboxController& controller = StartIncognitoAutocompleteWithoutMatches();
  EXPECT_FALSE(controller.IsPopupOpen());
}

class OmniboxPopupViewWebUIFullV2Test : public OmniboxPopupViewWebUITest {
 public:
  OmniboxPopupViewWebUIFullV2Test() {
    // interactive_ui_tests sets `ui_test_utils::BringBrowserWindowToFront()`
    // for the setup function by default, which causes timeouts on Windows bots.
    // Unset it here as this test does not strictly require the window to be in
    // front to verify state isolation.
    set_global_browser_set_up_function(nullptr);
    feature_list_full_v2_.InitWithFeatures(
        {omnibox::internal::kWebUIOmniboxPopup,
         omnibox::internal::kWebUIOmniboxFullPopup},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_full_v2_;
};

IN_PROC_BROWSER_TEST_F(OmniboxPopupViewWebUIFullV2Test, TabSwitchStateSync) {
  // Create a new tab.
  int initial_tab_index = browser()->GetTabStripModel()->active_index();
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());
  int new_tab_index = browser()->GetTabStripModel()->active_index();
  ASSERT_NE(initial_tab_index, new_tab_index);
  // Type text in the omnibox of the active tab (new tab) and select it.
  omnibox_view()->SetUserText(u"test query");
  omnibox_view()->SelectAll(false);
  gfx::Range initial_selection = omnibox_view()->GetSelectionBounds();

  // Directly notify the WebUI popup handler of the input state and selection
  // bounds. This ensures the backend state is cached and ready to be restored
  // or reset when switching tabs.
  auto* popup_view = static_cast<OmniboxPopupViewWebUI*>(
      location_bar()->GetOmniboxPopupView());
  auto* webui_controller = popup_view->popup_host()
                               ->GetWebUIContent()
                               ->contents_wrapper()
                               ->GetWebUIController();
  auto* popup_ui = static_cast<OmniboxPopupUI*>(webui_controller);
  if (auto* popup_handler = popup_ui ? popup_ui->popup_handler() : nullptr) {
    popup_handler->OnSelectionChanged(initial_selection, 10000, false);
  }

  // Switch to another tab (initial tab).
  browser()->GetTabStripModel()->ActivateTabAt(initial_tab_index);
  // Verify the text is isolated (not the typed text) in the other tab.
  EXPECT_NE(u"test query", omnibox_view()->GetText());
  // Switch back to the original tab (new tab).
  browser()->GetTabStripModel()->ActivateTabAt(new_tab_index);
  // Verify the text and selection are restored.
  EXPECT_EQ(u"test query", omnibox_view()->GetText());
  auto* popup_view_check = static_cast<OmniboxPopupViewWebUI*>(
      location_bar()->GetOmniboxPopupView());
  auto* webui_controller_check = popup_view_check->popup_host()
                                     ->GetWebUIContent()
                                     ->contents_wrapper()
                                     ->GetWebUIController();
  auto* popup_ui_check = static_cast<OmniboxPopupUI*>(webui_controller_check);
  if (auto* popup_handler_check =
          popup_ui_check ? popup_ui_check->popup_handler() : nullptr) {
    EXPECT_EQ(initial_selection, popup_handler_check->latest_selection());
  }
}

// TODO(crbug.com/536046012): Re-enable this test.
IN_PROC_BROWSER_TEST_F(OmniboxPopupViewWebUIFullV2Test,
                       DISABLED_TabSwitchNoSavedState) {
  // Create a new tab.
  int initial_tab_index = browser()->GetTabStripModel()->active_index();
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());

  // Focus the location bar to ensure the Omnibox has active focus.
  location_bar()->FocusLocation(/*is_user_initiated=*/true,
                                /*clear_focus_if_failed=*/false);

  // Type text in the omnibox of the active tab (new tab) and select it.
  omnibox_view()->SetUserText(u"test query");
  omnibox_view()->SelectAll(false);
  gfx::Range initial_selection = omnibox_view()->GetSelectionBounds();

  // Directly notify the WebUI popup handler of the input state and selection
  // bounds. This ensures the backend state is cached and ready to be restored
  // or reset when switching tabs.
  auto* popup_view = static_cast<OmniboxPopupViewWebUI*>(
      location_bar()->GetOmniboxPopupView());
  auto* webui_controller = popup_view->popup_host()
                               ->GetWebUIContent()
                               ->contents_wrapper()
                               ->GetWebUIController();
  auto* popup_ui = static_cast<OmniboxPopupUI*>(webui_controller);
  if (auto* popup_handler = popup_ui ? popup_ui->popup_handler() : nullptr) {
    popup_handler->OnSelectionChanged(initial_selection, 10000, false);
  }

  // Clear any saved omnibox state from the initial tab.
  content::WebContents* initial_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(initial_tab_index);
  initial_contents->RemoveUserData(OmniboxTabHelper::kOmniboxStateKey);

  // Switch back to the initial tab.
  browser()->GetTabStripModel()->ActivateTabAt(initial_tab_index);

  // Verify the selection matches the focus state when activating a tab with
  // no saved state.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    auto* popup_view_check = static_cast<OmniboxPopupViewWebUI*>(
        location_bar()->GetOmniboxPopupView());
    if (!popup_view_check || !popup_view_check->popup_host() ||
        !popup_view_check->popup_host()->GetWebUIContent() ||
        !popup_view_check->popup_host()
             ->GetWebUIContent()
             ->contents_wrapper()) {
      return false;
    }
    auto* webui_controller_check = popup_view_check->popup_host()
                                       ->GetWebUIContent()
                                       ->contents_wrapper()
                                       ->GetWebUIController();
    auto* popup_ui_check = static_cast<OmniboxPopupUI*>(webui_controller_check);
    auto* popup_handler_check =
        popup_ui_check ? popup_ui_check->popup_handler() : nullptr;
    const gfx::Range expected_selection = gfx::Range(0, 0);
    return popup_handler_check &&
           popup_handler_check->latest_selection() == expected_selection;
  }));
}

// Verifies that the Full WebUI popup widget excludes the bottom shadow margin
// when collapsed and includes it when expanded.
IN_PROC_BROWSER_TEST_F(OmniboxPopupViewWebUIFullV2Test,
                       CollapsedAndExpandedShadowMarginBounds) {
  auto* popup_view = static_cast<OmniboxPopupViewWebUI*>(
      location_bar()->GetOmniboxPopupView());
  ASSERT_TRUE(popup_view);
  // Sizes the widget through the presenter, which is the content's sizer.
  OmniboxPopupPresenterBase* presenter = this->presenter();
  ASSERT_TRUE(presenter);

  presenter->Show();
  views::Widget* widget = presenter->GetWidget();
  ASSERT_TRUE(widget);

  const gfx::Rect location_bar_bounds = location_bar()->BoundsInScreen();
  const gfx::Insets alignment_insets =
      FullWebUIOmniboxFrame::GetLocationBarAlignmentInsets();
  const gfx::Insets full_shadow_insets =
      RoundedOmniboxResultsFrame::GetShadowInsets();
  gfx::Insets collapsed_shadow_insets = full_shadow_insets;
  collapsed_shadow_insets.set_bottom(0);

  gfx::Rect expected_collapsed_bounds = location_bar_bounds;
  expected_collapsed_bounds.Inset(-alignment_insets);
  const int collapsed_content_height = expected_collapsed_bounds.height();
  expected_collapsed_bounds.Inset(-collapsed_shadow_insets);

  // When the page paints the shadow, the height it reports always includes its
  // full vertical shadow padding.
  const int reported_shadow_height = presenter->config().draw_shadow_in_webui
                                         ? full_shadow_insets.height()
                                         : 0;

  // Collapsed state: widget bounds exclude the bottom shadow margin.
  presenter->OnContentHeightChanged(collapsed_content_height +
                                    reported_shadow_height);
  EXPECT_EQ(widget->GetWindowBoundsInScreen(), expected_collapsed_bounds);

  // Expanded state: widget bounds include the bottom shadow margin.
  constexpr int kDropdownHeight = 200;
  presenter->OnContentHeightChanged(collapsed_content_height + kDropdownHeight +
                                    reported_shadow_height);
  gfx::Rect expected_expanded_bounds = location_bar_bounds;
  expected_expanded_bounds.Inset(-alignment_insets);
  expected_expanded_bounds.set_height(collapsed_content_height +
                                      kDropdownHeight);
  expected_expanded_bounds.Inset(-full_shadow_insets);
  EXPECT_EQ(widget->GetWindowBoundsInScreen(), expected_expanded_bounds);

  // Collapsing again excludes the bottom shadow margin.
  presenter->OnContentHeightChanged(collapsed_content_height +
                                    reported_shadow_height);
  EXPECT_EQ(widget->GetWindowBoundsInScreen(), expected_collapsed_bounds);

  presenter->Hide();
}

class OmniboxPopupDimensionsTest : public OmniboxPopupViewWebUITest,
                                   public testing::WithParamInterface<bool> {
 public:
  bool has_results() const { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(All, OmniboxPopupDimensionsTest, testing::Bool());

// Tests that the popup has the correct dimensions and alignment, both with
// and without results (for the base WebUI popup).
// Note: This expects the height to include alignment and shadow insets.
IN_PROC_BROWSER_TEST_P(OmniboxPopupDimensionsTest, DimensionsAndAnchoring) {
  auto* popup_view = static_cast<OmniboxPopupViewWebUI*>(
      location_bar()->GetOmniboxPopupView());
  ASSERT_TRUE(popup_view);

  if (has_results()) {
    // Creates a popup with results.
    CreatePopupForTestQuery();
  } else {
    popup_view->popup_host()->Show();
  }

  views::Widget* widget = popup_widget();
  ASSERT_TRUE(widget);

  gfx::Rect widget_bounds = widget->GetWindowBoundsInScreen();
  gfx::Rect location_bar_bounds = location_bar()->BoundsInScreen();

  gfx::Rect expected_bounds = location_bar_bounds;
  expected_bounds.Inset(
      -RoundedOmniboxResultsFrame::GetLocationBarAlignmentInsets());
  expected_bounds.Inset(-RoundedOmniboxResultsFrame::GetShadowInsets());

  // Width and bounds should match exactly.
  EXPECT_EQ(widget_bounds.width(), expected_bounds.width());
  EXPECT_EQ(widget_bounds.x(), expected_bounds.x());
  EXPECT_EQ(widget_bounds.y(), expected_bounds.y());
  int min_expected_height =
      location_bar_bounds.height() +
      RoundedOmniboxResultsFrame::GetLocationBarAlignmentInsets().height() +
      RoundedOmniboxResultsFrame::GetShadowInsets().height();
  EXPECT_GE(widget_bounds.height(), min_expected_height);

  popup_view->popup_host()->Hide();
}

#if BUILDFLAG(IS_WIN)
#define MAYBE_PopupResizeWindow DISABLED_PopupResizeWindow
#else
#define MAYBE_PopupResizeWindow PopupResizeWindow
#endif
IN_PROC_BROWSER_TEST_F(OmniboxPopupViewWebUITest, MAYBE_PopupResizeWindow) {
  CreatePopupForTestQuery();

  auto* popup_view = static_cast<OmniboxPopupViewWebUI*>(
      location_bar()->GetOmniboxPopupView());
  ASSERT_TRUE(popup_view);

  views::Widget* widget = popup_widget();
  ASSERT_TRUE(widget);

  // Resize window smaller.
  gfx::Rect current_browser_bounds = browser()->GetWindow()->GetBounds();
  gfx::Rect new_browser_bounds = current_browser_bounds;
  new_browser_bounds.set_width(current_browser_bounds.width() - 200);
  browser()->GetWindow()->SetBounds(new_browser_bounds);

  // Give it a moment to layout.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return browser()->GetWindow()->GetBounds().width() ==
           new_browser_bounds.width();
  }));

  gfx::Rect new_widget_bounds = widget->GetWindowBoundsInScreen();
  gfx::Rect location_bar_bounds = location_bar()->BoundsInScreen();
  gfx::Rect expected_bounds = location_bar_bounds;
  expected_bounds.Inset(
      -RoundedOmniboxResultsFrame::GetLocationBarAlignmentInsets());
  expected_bounds.Inset(-RoundedOmniboxResultsFrame::GetShadowInsets());

  EXPECT_EQ(new_widget_bounds.width(), expected_bounds.width());
  EXPECT_EQ(new_widget_bounds.x(), expected_bounds.x());

  // Resize window larger.
  new_browser_bounds.set_width(current_browser_bounds.width() + 200);
  browser()->GetWindow()->SetBounds(new_browser_bounds);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return browser()->GetWindow()->GetBounds().width() ==
           current_browser_bounds.width() + 200;
  }));

  new_widget_bounds = widget->GetWindowBoundsInScreen();
  location_bar_bounds = location_bar()->BoundsInScreen();
  expected_bounds = location_bar_bounds;
  expected_bounds.Inset(
      -RoundedOmniboxResultsFrame::GetLocationBarAlignmentInsets());
  expected_bounds.Inset(-RoundedOmniboxResultsFrame::GetShadowInsets());

  EXPECT_EQ(new_widget_bounds.width(), expected_bounds.width());
  EXPECT_EQ(new_widget_bounds.x(), expected_bounds.x());
}

namespace {

class TestPermissionPromptDelegate
    : public permissions::PermissionPrompt::Delegate {
 public:
  explicit TestPermissionPromptDelegate(content::WebContents* web_contents)
      : web_contents_(web_contents),
        embedded_prompt_flow_model_(web_contents, this) {
    request_list_.push_back(
        std::make_unique<permissions::MockPermissionRequest>(
            permissions::RequestType::kMicStream,
            permissions::PermissionRequestGestureType::GESTURE));
    embedded_prompt_flow_model_.set_prompt_variant(
        permissions::EmbeddedPermissionPromptFlowModel::Variant::kAsk);
  }

  const std::vector<std::unique_ptr<permissions::PermissionRequest>>& Requests()
      const override {
    return request_list_;
  }
  GURL GetRequestingOrigin() const override {
    return GURL(permissions::MockPermissionRequest::kDefaultOrigin);
  }
  GURL GetEmbeddingOrigin() const override {
    return GURL(permissions::MockPermissionRequest::kDefaultOrigin);
  }
  void Accept(const PromptOptions& prompt_options) override {}
  void AcceptThisTime(const PromptOptions& prompt_options) override {}
  void Deny(const PromptOptions& prompt_options) override {}
  void Dismiss(const PromptOptions& prompt_options) override {}
  void Ignore(const PromptOptions& prompt_options) override {}
  void SwitchToLoudPrompt() override {}
  GeolocationAccuracy GetInitialGeolocationAccuracySelection() const override {
    return GeolocationAccuracy::kPrecise;
  }
  std::optional<permissions::GeolocationPromptType> GetGeolocationPromptType()
      const override {
    return std::nullopt;
  }
  void FinalizeCurrentRequests() override {}
  void OpenHelpCenterLink(const ui::Event&) override {}
  void PreIgnoreQuietPrompt() override {}
  void SetManageClicked() override {}
  void SetLearnMoreClicked() override {}
  void SetHatsShownCallback(base::OnceCallback<void()> callback) override {}
  std::optional<permissions::PermissionUiSelector::QuietUiReason>
  ReasonForUsingQuietUi() const override {
    return std::nullopt;
  }
  bool ShouldCurrentRequestUseQuietUI() const override { return false; }
  bool ShouldDropCurrentRequestIfCannotShowQuietly() const override {
    return false;
  }
  bool WasCurrentRequestAlreadyDisplayed() override { return false; }
  void SetDismissOnTabClose() override {}
  void SetPromptShown() override {}
  void SetDecisionTime() override {}
  bool RecreateView() override { return false; }
  const permissions::PermissionPrompt* GetCurrentPrompt() const override {
    return nullptr;
  }
  permissions::EmbeddedPermissionPromptFlowModel* GetEmbeddedPromptFlowModel()
      const override {
    return const_cast<permissions::EmbeddedPermissionPromptFlowModel*>(
        &embedded_prompt_flow_model_);
  }
  base::WeakPtr<permissions::PermissionPrompt::Delegate> GetWeakPtr() override {
    return weak_factory_.GetWeakPtr();
  }
  content::WebContents* GetAssociatedWebContents() override {
    return web_contents_;
  }

 private:
  raw_ptr<content::WebContents> web_contents_;
  std::vector<std::unique_ptr<permissions::PermissionRequest>> request_list_;
  permissions::EmbeddedPermissionPromptFlowModel embedded_prompt_flow_model_;
  base::WeakPtrFactory<TestPermissionPromptDelegate> weak_factory_{this};
};

}  // namespace

// Verifies that when the regular WebUI Omnibox popup is open, creating a
// permission prompt via `PermissionPromptFactory` notifies the presenter
// synchronously and prevents the popup from closing.
IN_PROC_BROWSER_TEST_F(OmniboxPopupViewWebUITest,
                       PermissionPromptCreationLocksRegularWebUIPresenter) {
  if (!location_bar_view()) {
    GTEST_SKIP() << "Not applicable when WebUILocationBar is enabled.";
  }

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUINewTabPageURL)));

  CreatePopupForTestQuery();

  auto* popup_view = static_cast<OmniboxPopupViewWebUI*>(
      location_bar()->GetOmniboxPopupView());
  ASSERT_TRUE(popup_view);
  auto* presenter = location_bar_view()->GetOmniboxPopupPresenterForTesting();
  ASSERT_TRUE(presenter);
  EXPECT_TRUE(presenter->IsShown());

  // Initially, before `PermissionPromptFactory` runs, presenter is NOT locked.
  // (Verifies `PermissionRequestManager` did NOT set it).
  EXPECT_FALSE(presenter->IsPermissionPromptPreventingClose());

  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  TestPermissionPromptDelegate test_delegate(web_contents);

  // Directly call `PermissionPromptFactory::CreatePermissionPrompt`
  // synchronously.
  auto prompt = CreatePermissionPrompt(web_contents, &test_delegate);

  // Regular WebUI popup presenter MUST be locked synchronously by
  // `PermissionPromptFactory`.
  EXPECT_TRUE(presenter->IsPermissionPromptPreventingClose());
}

#if BUILDFLAG(IS_MAC)
class OmniboxPopupViewWebUIFrameCacheTest
    : public OmniboxPopupViewWebUITest,
      public testing::WithParamInterface<bool> {
  // TODO(crbug.com/538294830): Use base/test/with_feature_override.h instead.
 public:
  OmniboxPopupViewWebUIFrameCacheTest() {
    if (GetParam()) {
      feature_list_.InitWithFeatures(
          {::features::kHideDelegatedFrameHostMac},
          {omnibox::kOmniboxWebUIDeferShowUntilVisualStateReady,
           omnibox::kOmniboxWebUIDetachWebContentsOnHide});
    } else {
      feature_list_.InitWithFeatures(
          /*enabled_features=*/{},
          {omnibox::kOmniboxWebUIDeferShowUntilVisualStateReady,
           omnibox::kOmniboxWebUIDetachWebContentsOnHide,
           ::features::kHideDelegatedFrameHostMac});
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         OmniboxPopupViewWebUIFrameCacheTest,
                         testing::Bool());

IN_PROC_BROWSER_TEST_P(OmniboxPopupViewWebUIFrameCacheTest, FrameCacheUsage) {
  // During browser startup, other WebUIs (or the initial NTP view) might have
  // generated their own unlocked frames that are cached in memory. Purging
  // ensures the baseline is 0.
  content::PurgeUnlockedCompositorFrames();
  EXPECT_EQ(0u, content::GetUnlockedCompositorFrameCount());

  auto* popup_view = static_cast<OmniboxPopupViewWebUI*>(
      location_bar()->GetOmniboxPopupView());
  popup_view->popup_host()->Show();
  popup_view->UpdatePopupAppearance();

  popup_view->popup_host()->Hide();

  // Verify that the frame is correctly unlocked when the feature fix is
  // enabled.
  if (GetParam()) {
    EXPECT_EQ(1u, content::GetUnlockedCompositorFrameCount());
  } else {
    EXPECT_EQ(0u, content::GetUnlockedCompositorFrameCount());
  }
}

// Occluding a window must not unlock the frame of its visible tab. Otherwise
// the frame can be evicted, and the window shows up grey when it becomes
// visible again.
IN_PROC_BROWSER_TEST_P(OmniboxPopupViewWebUIFrameCacheTest,
                       OccludedTabKeepsFrameLocked) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  // Ensure the tab has embedded a surface, so its frame is tracked by the
  // FrameEvictionManager.
  content::WaitForCopyableViewInWebContents(web_contents);

  content::PurgeUnlockedCompositorFrames();
  ASSERT_EQ(0u, content::GetUnlockedCompositorFrameCount());

  web_contents->WasOccluded();
  ASSERT_EQ(content::Visibility::OCCLUDED, web_contents->GetVisibility());
  EXPECT_EQ(0u, content::GetUnlockedCompositorFrameCount());

  web_contents->WasShown();
}

// A tab that is occluded and then hidden must still unlock its frame, even
// though the occlusion already marked its RenderWidgetHost as hidden.
IN_PROC_BROWSER_TEST_P(OmniboxPopupViewWebUIFrameCacheTest,
                       OccludedThenHiddenTabUnlocksFrame) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::WaitForCopyableViewInWebContents(web_contents);

  content::PurgeUnlockedCompositorFrames();
  ASSERT_EQ(0u, content::GetUnlockedCompositorFrameCount());

  web_contents->WasOccluded();
  ASSERT_EQ(content::Visibility::OCCLUDED, web_contents->GetVisibility());
  EXPECT_EQ(0u, content::GetUnlockedCompositorFrameCount());

  web_contents->WasHidden();
  ASSERT_EQ(content::Visibility::HIDDEN, web_contents->GetVisibility());
  if (GetParam()) {
    EXPECT_EQ(1u, content::GetUnlockedCompositorFrameCount());
  } else {
    EXPECT_EQ(0u, content::GetUnlockedCompositorFrameCount());
  }

  web_contents->WasShown();
}
#endif

#if BUILDFLAG(IS_WIN)
class OmniboxPopupViewWebUIDesktopWidgetTest
    : public base::test::WithFeatureOverride,
      public OmniboxPopupViewWebUITest {
 public:
  OmniboxPopupViewWebUIDesktopWidgetTest()
      : base::test::WithFeatureOverride(features::kOmniboxPopupDesktopWidget) {}
};

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(OmniboxPopupViewWebUIDesktopWidgetTest);

IN_PROC_BROWSER_TEST_P(OmniboxPopupViewWebUIDesktopWidgetTest,
                       CreatesDesktopWidgetOnlyWhenFlagEnabled) {
  CreatePopupForTestQuery();
  views::Widget* widget = popup_widget();
  ASSERT_TRUE(widget);
  EXPECT_EQ(IsParamFeatureEnabled(), widget->GetIsDesktopWidget());
}
#endif  // BUILDFLAG(IS_WIN)

#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
