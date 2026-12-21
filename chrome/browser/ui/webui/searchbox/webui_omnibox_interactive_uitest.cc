// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>

#include "base/auto_reset.h"
#include "base/base64.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_context_menu_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_webui_creation.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_context_menu.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_aim_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_delegate.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_webui.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/views/omnibox/webui_readonly_omnibox.h"
#include "chrome/browser/ui/views/page_action/test_support/page_action_interactive_test_mixin.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/browser/ui/webui/searchbox/contextual_searchbox_test_utils.h"
#include "chrome/browser/ui/webui/searchbox/searchbox_interactive_test_mixin.h"
#include "chrome/browser/ui/webui/searchbox/searchbox_test_utils.h"
#include "chrome/browser/ui/webui/test_support/webui_interactive_test_mixin.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/contextual_search/mock_contextual_search_service.h"
#include "components/contextual_search/pref_names.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/aim_eligibility_service_features.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/browser/browser_accessibility_state.h"
#include "content/public/browser/scoped_accessibility_mode.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/file_system_chooser_test_helpers.h"
#include "net/base/url_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/aim_eligibility_response.pb.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/base/interaction/interaction_sequence.h"
#include "ui/base/interaction/polling_state_observer.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/controls/webview/webview.h"

namespace {
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kClassicPopupWebView);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kAimPopupWebView);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kNewTab);
// Whether the browser-side omnibox has focus; autocomplete only runs while it
// does.
DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                    kOmniboxFocusState);
// Whether the omnibox is in keyword mode; e.g. `@gemini`.
DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                    kOmniboxKeywordState);
// Current text displayed in the omnibox view.
DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(
    ui::test::PollingStateObserver<std::u16string>,
    kOmniboxTextState);

using DeepQuery = WebContentsInteractionTestUtil::DeepQuery;
const DeepQuery kClassicContextMenu = {
    "omnibox-popup-app", "omnibox-popup-contextual-entrypoint", "#context",
    "cr-composebox-contextual-entrypoint-button", "#entrypoint"};
const DeepQuery kDropdownContent = {"omnibox-popup-app",
                                    "cr-searchbox-dropdown", "#content"};
const DeepQuery kOmniboxPopup = {"omnibox-popup-app"};
const DeepQuery kClassicMatch = {"omnibox-popup-app", "cr-searchbox-dropdown",
                                 "cr-searchbox-match"};
const DeepQuery kClassicMatchText = {"omnibox-popup-app",
                                     "cr-searchbox-dropdown",
                                     "cr-searchbox-match", "#suggestion"};

const DeepQuery kAimInput = {"omnibox-aim-app", "#composebox",
                             "cr-composebox-input", "#input"};
const DeepQuery kVoiceSearch = {"omnibox-aim-app", "#composebox",
                                "#voiceSearch"};
const DeepQuery kCancelIcon = {"omnibox-aim-app", "#composebox",
                               "cr-composebox-input", "#cancelIcon"};
const DeepQuery kAimSubmit = {"omnibox-aim-app", "#composebox",
                              "cr-composebox-submit", "#submitContainer"};
const DeepQuery kComposeboxMatch1 = {"omnibox-aim-app", "#composebox",
                                     "#matches", "#match1", "#textContainer"};
// Target `#carousel` explicitly because `#composebox` also contains a hidden
// `#voiceSearchCarousel` element earlier in its shadow DOM.
const DeepQuery kComposeboxFileThumbnail = {"omnibox-aim-app", "#composebox",
                                            "#carousel",
                                            "cr-composebox-file-thumbnail"};
}  // namespace

class OmniboxWebUiInteractiveTestBase
    : public SearchboxInteractiveTestMixin<
          WebUiInteractiveTestMixin<InteractiveBrowserTest>> {
 public:
  OmniboxWebUiInteractiveTestBase() = default;
  ~OmniboxWebUiInteractiveTestBase() override = default;

 protected:
  static std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures(
      bool force_enable_aim) {
    std::vector<base::test::FeatureRefAndParams> features = {
        {omnibox::internal::kWebUIOmniboxPopup, {}},
        {omnibox::kOmniboxWebUIDeferShowUntilVisualStateReady, {}}};
    if (force_enable_aim) {
      features.emplace_back(omnibox::internal::kWebUIOmniboxAimPopup,
                            base::FieldTrialParams());
      base::FieldTrialParams simplification_params = {
          {omnibox::kWebUIOmniboxAimPopupAddContextButtonVariantParam.name,
           "below_results"},
          {omnibox::kHideClassicContextButton.name, "false"}};
      features.emplace_back(omnibox::internal::kWebUIOmniboxSimplification,
                            simplification_params);
      features.emplace_back(omnibox::kAimEnabled, base::FieldTrialParams());
      features.emplace_back(omnibox::kContextManagementInComposebox,
                            base::FieldTrialParams());
      features.emplace_back(omnibox::kContextManagementInOmnibox,
                            base::FieldTrialParams());
    }
    return features;
  }

  // Returns the currently visible `OmniboxPopupWebUIContent`. An
  // `OmniboxPopupView` may host multiple content views, but only one is
  // visible at any given time.
  auto GetActiveClassicPopupWebView() {
    return base::BindLambdaForTesting([this]() -> views::View* {
      auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
      if (!browser_view || !browser_view->GetLocationBar()) {
        return nullptr;
      }
      auto* popup_view = static_cast<OmniboxPopupViewWebUI*>(
          browser_view->GetLocationBar()->GetOmniboxPopupView());
      if (!popup_view || !popup_view->popup_host()) {
        return nullptr;
      }
      return popup_view->popup_host()->GetWebUIContent();
    });
  }

  auto WaitForClassicPopupReady() {
    return Steps(
        InAnyContext(
            WaitForShow(OmniboxPopupPresenterBase::kRoundedResultsFrame)),
        InAnyContext(InstrumentNonTabWebView(kClassicPopupWebView,
                                             GetActiveClassicPopupWebView())),
        InSameContext(WaitForWebContentsReady(
            kClassicPopupWebView, GURL(chrome::kChromeUIOmniboxPopupURL))));
  }

  // The browser-side omnibox model, which drives autocomplete and therefore
  // the popup.
  OmniboxEditModel* GetOmniboxEditModel() {
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->GetLocationBar()
        ->GetOmniboxController()
        ->edit_model();
  }

  // Focuses the omnibox and waits until the browser-side `OmniboxEditModel`
  // agrees that it is focused. With the WebUI toolbar `kOmniboxElementId` is a
  // `ui::TrackedElementWebUI`, and the focus only reaches the browser once the
  // renderer has reported it. Text entered before that is ignored, because
  // `OmniboxEditModel::UpdateInput()` early-returns on `!has_focus()`, so
  // autocomplete never runs and the popup never opens.
  auto FocusOmnibox() {
    return Steps(
        // The WebUI toolbar registers `kOmniboxElementId` once its document
        // has loaded.
        InAnyContext(WaitForShow(kOmniboxElementId)),
        // Focus the omnibox. For a WebUI omnibox this also focuses the WebView
        // hosting it, without which focusing the element has no effect.
        InAnyContext(FocusElement(kOmniboxElementId)),
        // Observe the browser-side focus.
        PollState(kOmniboxFocusState,
                  [this]() { return GetOmniboxEditModel()->has_focus(); }),
        // Wait until the browser knows the omnibox is focused.
        WaitForState(kOmniboxFocusState, true),
        // Release the state identifier so that it can be observed again.
        StopObservingState(kOmniboxFocusState));
  }

  auto WaitForOmniboxViewFocus(bool expected_focus) {
    return Steps(
        PollState(kOmniboxFocusState,
                  [this]() {
                    auto* browser_view =
                        BrowserView::GetBrowserViewForBrowser(browser());
                    if (!browser_view) {
                      return false;
                    }
                    if (auto* location_bar_view =
                            browser_view->GetLocationBarView()) {
                      return location_bar_view->omnibox_view() &&
                             location_bar_view->omnibox_view()->HasFocus();
                    }
                    if (auto* location_bar = browser_view->GetLocationBar()) {
                      auto* omnibox_view = static_cast<WebUIReadOnlyOmnibox*>(
                          location_bar->GetOmniboxView());
                      return omnibox_view && omnibox_view->has_focus();
                    }
                    return false;
                  }),
        WaitForState(kOmniboxFocusState, expected_focus),
        StopObservingState(kOmniboxFocusState));
  }

  auto WaitForOmniboxText(const std::u16string& expected_text) {
    return Steps(
        PollState(kOmniboxTextState,
                  [this]() -> std::u16string {
                    auto* browser_view =
                        BrowserView::GetBrowserViewForBrowser(browser());
                    if (!browser_view || !browser_view->GetLocationBar() ||
                        !browser_view->GetLocationBar()->GetOmniboxView()) {
                      return std::u16string();
                    }
                    return browser_view->GetLocationBar()
                        ->GetOmniboxView()
                        ->GetText();
                  }),
        WaitForState(kOmniboxTextState, expected_text),
        StopObservingState(kOmniboxTextState));
  }
};

class OmniboxWebUiInteractiveTest : public OmniboxWebUiInteractiveTestBase {
 public:
  OmniboxWebUiInteractiveTest() {
    feature_list_.InitWithFeaturesAndParameters(
        GetEnabledFeatures(/*force_enable_aim=*/false), {});
  }

 protected:
  // Enters Gemini mode in the omnibox and waits for the popup to be ready.
  auto EnterGeminiMode() {
    return Steps(
        // Focus the omnibox; nothing is typed into it before it has focus.
        FocusOmnibox(),
        // Type the starter pack keyword, which starts autocomplete.
        EnterText(kOmniboxElementId, u"@gemini"),
        // Wait for the popup's WebContents to exist and finish loading.
        WaitForClassicPopupReady(),
        // Wait for the matches themselves. TAB only steps into the `@gemini`
        // keyword row once they have arrived; before that it would simply move
        // focus out of the omnibox.
        InAnyContext(
            WaitForElementToRender(kClassicPopupWebView, kClassicMatchText)),
        // Press TAB to enter keyword mode.
        SendKeyPress(kOmniboxElementId, ui::VKEY_TAB),
        // Observe keyword mode. The key press is handled asynchronously, so
        // the following steps must not run until it has taken effect.
        PollState(
            kOmniboxKeywordState,
            [this]() { return GetOmniboxEditModel()->is_keyword_selected(); }),
        // Wait until TAB was consumed by the omnibox rather than moving focus.
        WaitForState(kOmniboxKeywordState, true),
        // Release the state identifier so that it can be observed again.
        StopObservingState(kOmniboxKeywordState));
  }

  auto WaitForElementToHide(const ui::ElementIdentifier& contents_id,
                            const DeepQuery& element) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kElementHides);
    StateChange element_hides;
    element_hides.event = kElementHides;
    element_hides.where = element;
    element_hides.test_function =
        "(el) => { let rect = el.getBoundingClientRect(); return rect.width "
        "=== 0 && rect.height === 0; }";
    return WaitForStateChange(contents_id, element_hides);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Ensures dropdown resurfaces if it goes away during an Omnibox session.
IN_PROC_BROWSER_TEST_F(OmniboxWebUiInteractiveTest, PopupResurfaces) {
  RunTestSequence(
      // Enter Gemini mode in Omnibox.
      AddInstrumentedTab(kNewTab, chrome::ChromeUINewTabURLAsGURL()),
      EnterGeminiMode(),
      // With a query entered, no matches should show.
      EnterText(kOmniboxElementId, u"q"),
      InAnyContext(
          WaitForElementToHide(kClassicPopupWebView, kDropdownContent)),
      // Pressing backspace should surface matches.
      SendKeyPress(kOmniboxElementId, ui::VKEY_BACK),
      InAnyContext(
          WaitForElementToRender(kClassicPopupWebView, kClassicMatchText)));
}

// Ensures matches show in Gemini mode when there is input, and that
// pressing enter still navigates to Gemini.
IN_PROC_BROWSER_TEST_F(OmniboxWebUiInteractiveTest, GeminiHidesVerbatimMatch) {
  RunTestSequence(
      // Enter Gemini mode in Omnibox.
      AddInstrumentedTab(kNewTab, chrome::ChromeUINewTabURLAsGURL()),
      EnterGeminiMode(),
      // With a query entered, no suggestion match should be shown.
      EnterText(kOmniboxElementId, u"query"),
      InAnyContext(
          WaitForElementToHide(kClassicPopupWebView, kDropdownContent)),
      // Send a real ENTER key to the browser window, which delivers it to the
      // focused omnibox and opens the selected match. Confirming should
      // navigate to the Gemini URL.
      SendKeyPress(kOmniboxElementId, ui::VKEY_RETURN),
      WaitForWebContentsNavigation(
          kNewTab, GURL(OmniboxFieldTrial::kGeminiUrlOverride.Get())));
}

// Ensures Gemini mode's null match; e.g. "<Type search term>" is hidden, and
// that clicking the default search suggestion navigates correctly.
// TODO(crbug.com/496926191): Re-enable after de-flaking.
IN_PROC_BROWSER_TEST_F(OmniboxWebUiInteractiveTest, GeminiHidesNullMatch) {
  RunTestSequence(
      // Enter Gemini mode in Omnibox.
      AddInstrumentedTab(kNewTab, chrome::ChromeUINewTabURLAsGURL()),
      EnterGeminiMode(),
      // Ensure the initial match is the default search suggestion.
      WaitForVerbatimMatch(kClassicPopupWebView, kClassicMatchText, "@gemini"),
      // Clicking the top match should navigate to a Google search results page.
      InSameContext(ClickElement(kClassicPopupWebView, kClassicMatch)),
      WaitForGoogleSearch(kNewTab, {{"q", "@gemini"}, {"oq", "@gemini"}}));
}

// TODO(crbug.com/496926191): Interactive tests involving verbatim matches are
// fickle, especially in the WebUI Omnibox popup. Since we have to wait for the
// `SetPage` call in the `SearchboxHandler` to complete before the popup can
// receive results, we can't guarantee that this test will always pass.

// class OmniboxSubmitInteractiveTest : public OmniboxWebUiInteractiveTestBase,
//                                      public testing::WithParamInterface<bool>
//                                      {
//  public:
//   OmniboxSubmitInteractiveTest() {
//     feature_list_.InitWithFeaturesAndParameters(
//         GetEnabledFeatures(/*force_enable_aim=*/false), {});
//   }

//   bool ClickMatch() const { return GetParam(); }

//  private:
//   base::test::ScopedFeatureList feature_list_;
// };

// INSTANTIATE_TEST_SUITE_P(All, OmniboxSubmitInteractiveTest, testing::Bool());

// IN_PROC_BROWSER_TEST_P(OmniboxSubmitInteractiveTest,
//                        SubmittingInputNavigatesToSearch) {
//   RunTestSequence(
//       // Open the Omnibox with a seeded history result (to avoid flakiness).
//       InstrumentTab(kNewTab), SeedSearchboxResult("a"),
//       FocusElement(kOmniboxElementId), EnterText(kOmniboxElementId, u"a"),
//       WaitForClassicPopupReady(),
//       InAnyContext(WaitForVerbatimMatch(kPopupWebView, kClassicMatchText,
//       "a")),
//       // Click the match or press enter depending on the test parameter.
//       If([this]() { return ClickMatch(); },
//          Then(InAnyContext(
//              ExecuteJsAt(kPopupWebView, kClassicMatchText, "el =>
//              el.click()")
//                  .SetMustRemainVisible(false))),
//          Else(SendKeyPress(kOmniboxElementId, ui::VKEY_RETURN))),
//       // Ensure google search occurs.
//       WaitForGoogleSearch(kNewTab, {{"q", "a"}}));
// }
// Ensures that the entrypoint is not shown in the popup whenever the AIM popup
// feature is disabled.
IN_PROC_BROWSER_TEST_F(OmniboxWebUiInteractiveTest, AimEntryPointHidden) {
  RunTestSequence(
      // Open the Omnibox.
      AddInstrumentedTab(kNewTab, chrome::ChromeUINewTabURLAsGURL()),
      FocusOmnibox(), EnterText(kOmniboxElementId, u"a"),
      WaitForClassicPopupReady(),
      // Ensure that there's no context menu button in the popup.
      InAnyContext(
          EnsureNotPresent(kClassicPopupWebView, kClassicContextMenu)));
}

class OmniboxAimWebUiInteractiveTestBase
    : public PageActionInteractiveTestMixin<OmniboxWebUiInteractiveTestBase> {
 public:
  OmniboxAimWebUiInteractiveTestBase() = default;
  ~OmniboxAimWebUiInteractiveTestBase() override = default;

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    PageActionInteractiveTestMixin<OmniboxWebUiInteractiveTestBase>::
        SetUpBrowserContextKeyedServices(context);
    ContextualSearchServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindOnce(BuildMockContextualSearchServiceInstance));
  }

  void SetUpOnMainThread() override {
    PageActionInteractiveTestMixin<
        OmniboxWebUiInteractiveTestBase>::SetUpOnMainThread();
    auto* theme_service =
        ThemeServiceFactory::GetForProfile(browser()->GetProfile());
    theme_service->UseDeviceTheme(false);
    theme_service->SetBrowserColorScheme(
        ThemeService::BrowserColorScheme::kLight);
  }

 protected:
  auto SetAimEligibleResponse() {
    return Do([this]() {
      auto* profile = browser()->GetProfile();
      auto* service = AimEligibilityServiceFactory::GetForProfile(profile);
      omnibox::AimEligibilityResponse response;
      response.set_is_eligible(true);
      response.set_is_fusebox_eligible(true);
      response.set_is_cobrowse_eligible(true);
      auto* config = response.mutable_searchbox_config();
      config->mutable_rule_set();
      auto* tool_config = config->add_tool_configs();
      tool_config->set_tool(omnibox::TOOL_MODE_DEEP_SEARCH);
      tool_config->mutable_rule()->set_allow_all_input_types(true);

      auto* input_config = config->add_input_type_configs();
      input_config->set_input_type(omnibox::INPUT_TYPE_LENS_IMAGE);

      auto* input_config2 = config->add_input_type_configs();
      input_config2->set_input_type(omnibox::INPUT_TYPE_LENS_FILE);

      auto* input_config3 = config->add_input_type_configs();
      input_config3->set_input_type(omnibox::INPUT_TYPE_BROWSER_TAB);

      std::string serialized;
      response.SerializeToString(&serialized);
      service->SetEligibilityResponseForDebugging(
          base::Base64Encode(serialized));
      ASSERT_TRUE(
          base::test::RunUntil([&]() { return service->IsAimEligible(); }));
    });
  }
  auto GetActiveAimPopupWebView() {
    return base::BindLambdaForTesting([this]() -> views::View* {
      auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
      if (!browser_view || !browser_view->GetLocationBar()) {
        return nullptr;
      }
      auto* presenter_delegate =
          browser_view->GetLocationBar()->GetPresenterDelegate();
      if (!presenter_delegate) {
        return nullptr;
      }
      auto* aim_presenter = presenter_delegate->GetOmniboxPopupAimPresenter();
      if (!aim_presenter) {
        return nullptr;
      }
      return aim_presenter->GetWebUIContent();
    });
  }

  auto WaitForAimPopupReady() {
    return Steps(
        InAnyContext(
            WaitForShow(OmniboxPopupPresenterBase::kRoundedResultsFrame)),
        InAnyContext(InstrumentNonTabWebView(kAimPopupWebView,
                                             GetActiveAimPopupWebView())),
        InSameContext(WaitForWebContentsReady(
            kAimPopupWebView, GURL(chrome::kChromeUIOmniboxPopupAimURL))));
  }

  // Opens the AIM popup by clicking the page action icon.
  auto OpenAimPopup() {
    return Steps(
        FocusOmnibox(), WaitForPageActionChipVisible(kActionAiMode),
        InvokePageAction(kActionAiMode), WaitForAimPopupReady(),
        InAnyContext(WaitForElementToRender(kAimPopupWebView, kAimInput)),
        InAnyContext(ExecuteJsAt(
            kAimPopupWebView, {"omnibox-aim-app", "#composebox"},
            "el => { "
            "el.setBaseSearchboxLayoutModeForTesting('TallBottomContext'); "
            "el.hasAllowedInputs = true; }")));
  }

  // Opens the AIM popup in a new tab to ensure a clean state.
  auto OpenAimPopupInNewTab() {
    return Steps(AddInstrumentedTab(kNewTab, chrome::ChromeUINewTabURLAsGURL()),
                 OpenAimPopup());
  }

  auto WaitForAimInputValue(const ui::ElementIdentifier& contents_id,
                            const DeepQuery& element,
                            const std::string& expected_value) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kAimInputValueChanged);
    StateChange value_changed;
    value_changed.event = kAimInputValueChanged;
    value_changed.where = element;
    value_changed.test_function =
        base::StringPrintf("(el) => el.value === '%s'", expected_value.c_str());
    value_changed.continue_across_navigation = true;
    return WaitForStateChange(contents_id, value_changed);
  }

  auto WaitForAimSubmitEnabled(const ui::ElementIdentifier& contents_id) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kAimSubmitEnabled);
    StateChange submit_enabled;
    submit_enabled.event = kAimSubmitEnabled;
    submit_enabled.where = DeepQuery{"omnibox-aim-app", "#composebox"};
    submit_enabled.test_function = "(el) => el && el.canSubmitFilesAndInput";
    submit_enabled.continue_across_navigation = true;
    return Steps(WaitForElementToRender(contents_id, kAimSubmit),
                 WaitForStateChange(contents_id, submit_enabled));
  }

  auto WaitForOmniboxAimStateReady(
      const ui::ElementIdentifier& omnibox_context_entrypoint_contents_id) {
    return SearchboxInteractiveTestMixin::WaitForOmniboxAimStateReady(
        omnibox_context_entrypoint_contents_id, kOmniboxPopup);
  }

  auto InputAimPopupText(const std::string& text) {
    // Simulate character-by-character input to ensure all 'input' events are
    // fired and processed by the WebUI. This prevents flakiness that occurs
    // when setting the value all at once, which might miss intermediate state
    // updates.
    return Steps(
        InSameContext(ExecuteJsAt(kAimPopupWebView, kAimInput,
                                  base::StringPrintf(R"(el => {
              const fullText = '%s';
              for (let i = 0; i < fullText.length; i++) {
                el.value = fullText.substring(0, i + 1);
                el.dispatchEvent(new Event('input'));
              }
            })",
                                                     text.c_str()))),
        InAnyContext(WaitForAimInputValue(kAimPopupWebView, kAimInput, text)),
        InAnyContext(WaitForAimSubmitEnabled(kAimPopupWebView)));
  }

  auto WaitForAimPopupTallLayoutSettled() {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kAimLayoutSettled);
    StateChange layout_settled;
    layout_settled.event = kAimLayoutSettled;
    layout_settled.where = DeepQuery{"omnibox-aim-app", "#composebox"};
    layout_settled.test_function =
        "(el) => window.innerHeight > 170 || el.offsetHeight > 170";
    layout_settled.continue_across_navigation = true;
    return InAnyContext(WaitForStateChange(kAimPopupWebView, layout_settled));
  }

  auto ClickAimSubmit(const ui::ElementIdentifier& contents_id) {
    return InAnyContext(ExecuteJsAt(contents_id, kAimSubmit, "el => el.click()")
                            .SetMustRemainVisible(false));
  }

  auto RemoveFocusFromPopup() {
    return Steps(InAnyContext(MoveMouseTo(kToolbarAppMenuButtonElementId)),
                 InSameContext(ClickMouse()),
                 InAnyContext(WaitForHide(
                     OmniboxPopupPresenterBase::kRoundedResultsFrame)));
  }
};

class OmniboxAimWebUiInteractiveTest
    : public OmniboxAimWebUiInteractiveTestBase {
 public:
  OmniboxAimWebUiInteractiveTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        GetEnabledFeatures(/*force_enable_aim=*/true);
    feature_list_.InitWithFeaturesAndParameters(
        enabled_features, {omnibox::kAimServerEligibilityEnabled,
                           omnibox::kAimFuseboxEligibilityCheckEnabled,
                           omnibox::kComposeboxPersistentAimButtonOmnibox});
  }

  std::unique_ptr<content::ScopedAccessibilityMode> scoped_accessibility_mode_;

 protected:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(OmniboxAimWebUiInteractiveTest,
                       RestoresFocusToLocationBarOnHideWithScreenReader) {
  RunTestSequence(
      // Enable screen reader mode.
      Do([this]() {
        scoped_accessibility_mode_ =
            content::BrowserAccessibilityState::GetInstance()
                ->CreateScopedModeForProcess(ui::AXMode::kScreenReader);
      }),
      // Open the AIM popup.
      OpenAimPopupInNewTab(),
      // Verify popup's web contents have focus.
      CheckJsResult(kAimPopupWebView, "() => document.hasFocus()", true),
      WaitForOmniboxViewFocus(false),
      // Hide the popup.
      InAnyContext(
          ExecuteJsAt(kAimPopupWebView, kCancelIcon, "el => el.click()")),
      InAnyContext(
          WaitForHide(OmniboxPopupPresenterBase::kRoundedResultsFrame)),
      // Verify location bar has focus.
      WaitForOmniboxViewFocus(true));
}

IN_PROC_BROWSER_TEST_F(OmniboxAimWebUiInteractiveTest,
                       FocusesWebContentsOnNavigationWithScreenReader) {
  RunTestSequence(
      // Enable screen reader mode.
      Do([this]() {
        scoped_accessibility_mode_ =
            content::BrowserAccessibilityState::GetInstance()
                ->CreateScopedModeForProcess(ui::AXMode::kScreenReader);
      }),
      // Open the AIM popup.
      OpenAimPopupInNewTab(),
      // Verify web contents have focus.
      CheckJsResult(kAimPopupWebView, "() => document.hasFocus()", true),
      // Trigger a search.
      InputAimPopupText("foo"),
      // Wait for the UI to settle.
      WaitForAimPopupTallLayoutSettled(),
      // Click Submit.
      ClickAimSubmit(kAimPopupWebView),
      WaitForGoogleSearch(kNewTab, {{"q", "foo"}}),
      // Verify tab has focus and not the location bar.
      CheckJsResult(kNewTab, "() => document.hasFocus()", true),
      WaitForOmniboxViewFocus(false));
}

// TODO(crbug.com/505548434, crbug.com/517370516): Flaky on Mac, Win and Linux.
// TODO(crbug.com/524892796): Broken on ChromeOS.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
#define MAYBE_ClassicContextMenuOpensDeepSearch \
  DISABLED_ClassicContextMenuOpensDeepSearch
#else
#define MAYBE_ClassicContextMenuOpensDeepSearch \
  ClassicContextMenuOpensDeepSearch
#endif
IN_PROC_BROWSER_TEST_F(OmniboxAimWebUiInteractiveTest,
                       MAYBE_ClassicContextMenuOpensDeepSearch) {
  const DeepQuery kDeepSearchChip = {"omnibox-aim-app", "#composebox",
                                     "cr-composebox-tool-chip"};
  RunTestSequence(
      SetAimEligibleResponse(),
      // Open the classic popup.
      AddInstrumentedTab(kNewTab, chrome::ChromeUINewTabURLAsGURL()),
      FocusElement(kOmniboxElementId), EnterText(kOmniboxElementId, u"a"),
      WaitForClassicPopupReady(),
      // Wait for the context menu button to render in the popup.
      InAnyContext(
          WaitForElementToRender(kClassicPopupWebView, kClassicContextMenu)),
      // Open the context menu and click "Deep Search".
      InSameContext(ClickElement(kClassicPopupWebView, kClassicContextMenu)),
      InAnyContext(
          WaitForShow(OmniboxContextMenuController::kDeepResearchIdForTesting)),
      InSameContext(SelectMenuItem(
          OmniboxContextMenuController::kDeepResearchIdForTesting)),
      // Wait for classic popup to hide and AIM popup to show.
      InAnyContext(WaitForHide(kClassicPopupWebView)), WaitForAimPopupReady(),
      // Wait for deep search chip to render in AIM popup.
      InAnyContext(WaitForElementToRender(kAimPopupWebView, kDeepSearchChip)));
}

#if BUILDFLAG(IS_MAC)
// TODO(crbug.com/570224989): On Mac, the classic popup stays open after a tab
// is picked from its context menu if that menu created the AI Mode popup's
// page. Mac doesn't create the page on demand in production.
class OmniboxAimWebUiTabContextInteractiveTest
    : public OmniboxAimWebUiInteractiveTest {
 private:
  base::AutoReset<bool> create_popup_webui_on_demand_ =
      omnibox::SetCreatePopupWebUIOnDemandForTesting(false);
};
#else
using OmniboxAimWebUiTabContextInteractiveTest = OmniboxAimWebUiInteractiveTest;
#endif  // BUILDFLAG(IS_MAC)

IN_PROC_BROWSER_TEST_F(OmniboxAimWebUiTabContextInteractiveTest,
                       QueryWithTabContext) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFirstTab);
  ASSERT_TRUE(embedded_test_server()->Start());

  // Force a larger window size to give the popup room to grow.
  browser()->GetWindow()->SetBounds(gfx::Rect(0, 0, 1280, 1024));

  browser()->GetProfile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kElementVisibleInViewport);
  StateChange visible_in_viewport;
  visible_in_viewport.event = kElementVisibleInViewport;
  visible_in_viewport.where = kClassicContextMenu;
  visible_in_viewport.test_function = R"(
    (el) => {
      const rect = el.getBoundingClientRect();
      return rect.top >= 0 && rect.bottom <= window.innerHeight;
    }
  )";

  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kAimSubmitVisibleAndLayoutSettled);
  StateChange submit_visible_and_layout_settled;
  submit_visible_and_layout_settled.event = kAimSubmitVisibleAndLayoutSettled;
  submit_visible_and_layout_settled.where = {"omnibox-aim-app", "#composebox",
                                             "cr-composebox-submit",
                                             "#submitIcon"};
  submit_visible_and_layout_settled.test_function = R"(
    (el) => {
      const rect = el.getBoundingClientRect();
      return window.getComputedStyle(el).opacity === '1' &&
             rect.width > 0 &&
             rect.bottom <= window.innerHeight &&
             rect.top >= 0 &&
             document.body.scrollHeight <= window.innerHeight;
    }
  )";
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kClassicContextMenuExists);
  StateChange classic_context_menu_exists;
  classic_context_menu_exists.event = kClassicContextMenuExists;
  classic_context_menu_exists.where = kClassicContextMenu;
  classic_context_menu_exists.test_function = "(el) => el !== null";

  RunTestSequence(
      SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                              "Screenshot not supported in all test modes."),
      // Open a webpage and NTP in separate tabs.
      AddInstrumentedTab(kFirstTab,
                         embedded_test_server()->GetURL("/title1.html")),
      AddInstrumentedTab(kNewTab, chrome::ChromeUINewTabURLAsGURL()),
      SetAimEligibleResponse(),
      // Focus the Omnibox and type to trigger the classic popup.
      FocusOmnibox(), EnterText(kOmniboxElementId, u"a"),

      // Wait for the popup to open and the context menu entrypoint to be ready.
      WaitForClassicPopupReady(),
      InAnyContext(WaitForOmniboxAimStateReady(kClassicPopupWebView)),
      InAnyContext(WaitForStateChange(kClassicPopupWebView,
                                      classic_context_menu_exists)),
      // Wait for the element to be within the viewport bounds.
      InSameContext(
          WaitForStateChange(kClassicPopupWebView, visible_in_viewport)),

  // Click the context menu and select the first tab.
#if BUILDFLAG(IS_WIN)
      // On Windows with pixel tests enabled, physical clicks fail because
      // the element is outside the omnibox frame bounds. Trigger the click
      // via JS to bypass physical bounds checks.
      InSameContext(ExecuteJsAt(kClassicPopupWebView, kClassicContextMenu,
                                "el => el.click()")),
#else
      InSameContext(ClickElement(kClassicPopupWebView, kClassicContextMenu)),
#endif
      InAnyContext(WaitForShow(
          OmniboxContextMenuController::kSharedTabsSubmenuIdForTesting)),
      InSameContext(SelectMenuItem(
          OmniboxContextMenuController::kSharedTabsSubmenuIdForTesting)),
      InAnyContext(WaitForShow(
          OmniboxContextMenuController::kFirstTabMenuItemIdForTesting)),
      InSameContext(SelectMenuItem(
          OmniboxContextMenuController::kFirstTabMenuItemIdForTesting)),
      InAnyContext(WaitForHide(kClassicPopupWebView)),

      // Verify that it transitions to the AIM popup with the tab context.
      WaitForAimPopupReady(),
      InAnyContext(WaitForElementToRender(kAimPopupWebView, kAimInput)),
      WaitForJsConditionAt(
          kAimPopupWebView, {"omnibox-aim-app", "#composebox"},
          "el => el && el.attachedContext && el.attachedContext.size === 1 && "
          "el.fileUploadsComplete"),
      InAnyContext(WaitForElementToRender(
          kAimPopupWebView,
          {"omnibox-aim-app", "#composebox", "#contextEntrypoint",
           "composebox-favicon-group"})),

      // Type a query, wait for layout to settle, and freeze Shadow DOM
      // animations before capturing the screenshot.
      InputAimPopupText("foo"),
      InSameContext(WaitForElementToRender(kAimPopupWebView, kAimSubmit)),
      InSameContext(WaitForStateChange(kAimPopupWebView,
                                       submit_visible_and_layout_settled)),
      PrepareWebUiForPixelTest(kAimPopupWebView),
      InAnyContext(Screenshot(kAimPopupWebView, "AimPopupQueryWithTabContext",
                              "8802716")),
      ClickAimSubmit(kAimPopupWebView),

      // Verify navigation to Google Search with the query.
      WaitForGoogleSearch(kNewTab, {{"q", "foo"}}));
}

IN_PROC_BROWSER_TEST_F(OmniboxAimWebUiInteractiveTest, TextTransfersOnDismiss) {
  RunTestSequence(
      // Open the AIM popup.
      OpenAimPopupInNewTab(),
      // Write something into the input field.
      InputAimPopupText("foo"),
      // Close the popup by removing focus from it.
      RemoveFocusFromPopup(),
      // Ensure text transfers to the Omnibox.
      WaitForOmniboxText(u"foo"));
}

IN_PROC_BROWSER_TEST_F(OmniboxAimWebUiInteractiveTest, TextTransfersOnEscape) {
  RunTestSequence(
      // Open the AIM popup.
      OpenAimPopupInNewTab(),
      // Write something into the input field.
      InputAimPopupText("foo bar"),
      // Press Escape to close the popup.
      SendKeyPress(kOmniboxElementId, ui::VKEY_ESCAPE),
      InAnyContext(
          WaitForHide(OmniboxPopupPresenterBase::kRoundedResultsFrame)),
      // Ensure text transfers to the Omnibox.
      WaitForOmniboxText(u"foo bar"));
}

IN_PROC_BROWSER_TEST_F(OmniboxAimWebUiInteractiveTest,
                       AimPopupTypedSuggestions) {
  RunTestSequence(
      // Open the AIM popup.
      OpenAimPopupInNewTab(),
      // Write something into the input field.
      InputAimPopupText("foo bar"),
      // Wait for suggestion to appear.
      WaitForMatch(kAimPopupWebView, kComposeboxMatch1, "suggestion-1"),
      // Click the match.
      InSameContext(ClickElement(kAimPopupWebView, kComposeboxMatch1)),
      // Ensure Google search occurs.
      WaitForGoogleSearch(kNewTab, {{"q", "suggestion-1"}}));
}

struct AimSearchParam {
  bool is_voice = false;
  bool submit_via_keyboard = false;
};

class OmniboxAimSearchFulfillmentTest
    : public OmniboxAimWebUiInteractiveTestBase,
      public testing::WithParamInterface<AimSearchParam> {
 public:
  OmniboxAimSearchFulfillmentTest() {
    feature_list_.InitWithFeaturesAndParameters(
        GetEnabledFeatures(/*force_enable_aim=*/true),
        {omnibox::kAimServerEligibilityEnabled,
         omnibox::kAimFuseboxEligibilityCheckEnabled,
         omnibox::kComposeboxPersistentAimButtonOmnibox});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    OmniboxAimSearchFulfillmentTest,
    testing::Values(AimSearchParam{},
                    AimSearchParam{.submit_via_keyboard = true},
                    AimSearchParam{.is_voice = true}),
    [](const testing::TestParamInfo<AimSearchParam>& info) {
      return base::StringPrintf(
          "%s%s", info.param.is_voice ? "Voice" : "Typed",
          info.param.submit_via_keyboard ? "Keyboard" : "Click");
    });

IN_PROC_BROWSER_TEST_P(OmniboxAimSearchFulfillmentTest,
                       SearchNavigatesOnSubmit) {
  const AimSearchParam& param = GetParam();
  const std::string query = "query";
  RunTestSequence(
      // Open a new tab to ensure a clean state.
      AddInstrumentedTab(kNewTab, chrome::ChromeUINewTabURLAsGURL()),
      // Open the AIM popup.
      OpenAimPopup(),
      // Write something into the input field.
      param.is_voice
          ? TriggerAimVoiceSearch(kAimPopupWebView, kVoiceSearch, query)
          : InputAimPopupText(query),
      // Submit query by pressing enter key or by clicking the submit button.
      // Skip this step if voice search auto-submits. Submitting closes the
      // popup, which can happen before the key press step returns, so the
      // popup is allowed to hide during the step.
      If([&]() { return !param.is_voice; },
         Then(param.submit_via_keyboard
                  ? InAnyContext(
                        SendKeyPress(kAimPopupWebView, ui::VKEY_RETURN)
                            .SetMustRemainVisible(false))
                  : Steps(WaitForAimPopupTallLayoutSettled(),
                          ClickAimSubmit(kAimPopupWebView)))),
      // Ensure tab navigates to a Google search results page.
      WaitForGoogleSearch(kNewTab, {{"q", query}}));
}

struct OmniboxAimUploadInteractiveTestParams {
  ui::ElementIdentifier upload_context_menu_item_id;
  std::string file_name;
};

class OmniboxAimUploadInteractiveTest
    : public OmniboxAimWebUiInteractiveTestBase,
      public testing::WithParamInterface<
          OmniboxAimUploadInteractiveTestParams> {
 public:
  OmniboxAimUploadInteractiveTest() {
    auto enabled_features = GetEnabledFeatures(/*force_enable_aim=*/true);
    feature_list_.InitWithFeaturesAndParameters(
        enabled_features, {omnibox::kAimServerEligibilityEnabled,
                           omnibox::kAimFuseboxEligibilityCheckEnabled,
                           omnibox::kComposeboxPersistentAimButtonOmnibox});
  }

  void SetUpOnMainThread() override {
    OmniboxAimWebUiInteractiveTestBase::SetUpOnMainThread();
    scoped_config_ =
        std::make_unique<ntp_composebox::ScopedFeatureConfigForTesting>();
    scoped_config_->Get().config.mutable_composebox()->set_max_num_files(5);
    // File upload size limit: 100 MiB.
    scoped_config_->Get()
        .config.mutable_composebox()
        ->mutable_attachment_upload()
        ->set_max_size_bytes(100 * 1024 * 1024);
    scoped_config_->Get()
        .config.mutable_composebox()
        ->mutable_attachment_upload()
        ->set_mime_types_allowed(".pdf,application/pdf");
    scoped_config_->Get()
        .config.mutable_composebox()
        ->mutable_image_upload()
        ->set_downscale_max_image_size(1000 * 1000);
    scoped_config_->Get()
        .config.mutable_composebox()
        ->mutable_image_upload()
        ->set_mime_types_allowed(".png,image/png");
  }

  void TearDownOnMainThread() override {
    scoped_config_.reset();
    OmniboxAimWebUiInteractiveTestBase::TearDownOnMainThread();
  }

  // Waits until the AI Mode popup's page has bound its composebox handler.
  // Production creates that page after the window's first frame, and a file
  // picked before the page binds has no handler to take it.
  auto WaitForAimComposeboxHandler() {
    // Whether the AI Mode popup's page has bound its composebox handler.
    DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                        kAimComposeboxHandlerState);
    return Steps(
        PollState(kAimComposeboxHandlerState,
                  [this]() {
                    auto* aim_presenter =
                        BrowserView::GetBrowserViewForBrowser(browser())
                            ->GetLocationBar()
                            ->GetPresenterDelegate()
                            ->GetOmniboxPopupAimPresenter();
                    OmniboxPopupWebUIBaseContent* aim_content =
                        aim_presenter ? aim_presenter->GetWebUIContent()
                                      : nullptr;
                    return aim_content &&
                           OmniboxContextMenuController::
                                   GetContextualSearchboxHandler(
                                       aim_content->GetWrappedWebContents()) !=
                               nullptr;
                  }),
        WaitForState(kAimComposeboxHandlerState, true),
        StopObservingState(kAimComposeboxHandlerState));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<ntp_composebox::ScopedFeatureConfigForTesting> scoped_config_;
  // These tests pick a file for the AI Mode popup's page from the classic
  // popup, which needs that page to have bound its handler by then.
  // Production creates it ahead of time, but browser tests otherwise create it
  // only when it is needed (on show, or when the "+" menu opens), which starts
  // its load too late for the picked file (see `InProcessBrowserTest`).
  base::AutoReset<bool> create_popup_webui_on_demand_ =
      omnibox::SetCreatePopupWebUIOnDemandForTesting(false);
};

INSTANTIATE_TEST_SUITE_P(
    All,
    OmniboxAimUploadInteractiveTest,
    testing::ValuesIn(std::vector<OmniboxAimUploadInteractiveTestParams>{
        {
            .upload_context_menu_item_id =
                OmniboxContextMenuController::kImageUploadMenuItemIdForTesting,
            .file_name = "handbag.png",
        },
        {
            .upload_context_menu_item_id =
                OmniboxContextMenuController::kFileUploadMenuItemIdForTesting,
            .file_name = "pdf/test.pdf",
        },
    }),
    [](const testing::TestParamInfo<OmniboxAimUploadInteractiveTestParams>&
           info) {
      std::string name = info.param.file_name;
      base::ReplaceChars(name, ".", "_", &name);
      base::ReplaceChars(name, "/", "_", &name);
      std::string prefix =
          info.param.upload_context_menu_item_id ==
                  OmniboxContextMenuController::kImageUploadMenuItemIdForTesting
              ? "ImageUpload_"
              : "FileUpload_";
      return prefix + name;
    });

// This tests the following CUJ:
//  (1) User opens a new tab and types into the Omnibox.
//  (2) The classic Omnibox popup opens with the "+" context button.
//  (3) User clicks the "+" button and selects image or file upload.
//  (4) User picks a file in the file dialog.
//  (5) The classic popup closes and the AI Mode popup opens.
//  (6) The picked file's thumbnail shows in the AI Mode composebox.
//  (7) User types a query and presses Enter.
//  (8) The tab navigates to a Google search for the query.
IN_PROC_BROWSER_TEST_P(OmniboxAimUploadInteractiveTest,
                       ClassicContextMenuUploadTriggersAimPopup) {
  base::FilePath test_data_dir;
  ASSERT_TRUE(base::PathService::Get(chrome::DIR_TEST_DATA, &test_data_dir));
  base::FilePath file_path = test_data_dir.AppendASCII(GetParam().file_name);

  content::ScopedSelectFileDialogFactory dialog_factory(
      std::vector<base::FilePath>{file_path});

  RunTestSequence(
      Do([this]() {
        browser()->GetProfile()->GetPrefs()->SetInteger(
            contextual_search::kSearchContentSharingSettings,
            static_cast<int>(contextual_search::
                                 SearchContentSharingSettingsValue::kEnabled));
      }),
      SetAimEligibleResponse(),
      // Open the classic popup.
      AddInstrumentedTab(kNewTab, chrome::ChromeUINewTabURLAsGURL()),
      // Seed a result to ensure the classic popup is visible.
      SeedSearchboxResult("result"),
      // Focus on the Omnibox and enter text to trigger the classic popup and
      // wait for it to be ready.
      FocusElement(kOmniboxElementId), EnterText(kOmniboxElementId, u"result"),
      WaitForClassicPopupReady(),
      // Wait for the AI Mode popup's page to be able to take the file.
      WaitForAimComposeboxHandler(),
      // Wait for the context menu button to render.
      InAnyContext(
          WaitForElementToRender(kClassicPopupWebView, kClassicContextMenu)),
      InAnyContext(ScrollIntoView(kClassicPopupWebView, kClassicContextMenu)),
      // Open the context menu and click upload.
      InSameContext(ClickElement(kClassicPopupWebView, kClassicContextMenu)),
      InAnyContext(WaitForShow(GetParam().upload_context_menu_item_id)),
      InAnyContext(SelectMenuItem(GetParam().upload_context_menu_item_id)),
      // Wait for classic popup to hide.
      InAnyContext(WaitForHide(kClassicPopupWebView)),
      // Wait for AIM popup to open.
      WaitForAimPopupReady(),
      // Wait for thumbnail to render in AIM popup.
      InAnyContext(
          WaitForElementToRender(kAimPopupWebView, kComposeboxFileThumbnail)),
      // Type a query and submit.
      InputAimPopupText("test"),
      InAnyContext(SendKeyPress(kOmniboxElementId, ui::VKEY_RETURN)),
      // Ensure Google search occurs.
      WaitForGoogleSearch(kNewTab, {{"q", "test"}}));
}

class WebUIOmniboxSimplificationInteractiveTest
    : public OmniboxAimWebUiInteractiveTestBase {
 public:
  WebUIOmniboxSimplificationInteractiveTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features;
    for (auto& feature : GetEnabledFeatures(/*force_enable_aim=*/true)) {
      if (feature.feature.get().name !=
          omnibox::internal::kWebUIOmniboxSimplification.name) {
        enabled_features.push_back(feature);
      }
    }
    enabled_features.emplace_back(
        omnibox::internal::kWebUIOmniboxSimplification,
        base::FieldTrialParams{
            {omnibox::kWebUIOmniboxAimPopupAddContextButtonVariantParam.name,
             "below_results"},
            {omnibox::kHideClassicContextButton.name, "false"},
            {"Omnibox_ContextButtonHasBackground", "true"},
            {"Omnibox_ContextButtonShapeIsOblong", "true"}});
    feature_list_.InitWithFeaturesAndParameters(
        enabled_features, {omnibox::kAimServerEligibilityEnabled,
                           omnibox::kAimFuseboxEligibilityCheckEnabled});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebUIOmniboxSimplificationInteractiveTest,
                       HasBackgroundApplied) {
  RunTestSequence(
      SetAimEligibleResponse(),
      AddInstrumentedTab(kNewTab, chrome::ChromeUINewTabURLAsGURL()),
      SeedSearchboxResult("a"), FocusOmnibox(),
      EnterText(kOmniboxElementId, u"a"), WaitForClassicPopupReady(),
      InAnyContext(WaitForOmniboxAimStateReady(kClassicPopupWebView)),
      InAnyContext(
          WaitForElementToRender(kClassicPopupWebView, kClassicContextMenu)),
      InSameContext(CheckJsResultAt(
          kClassicPopupWebView, kClassicContextMenu,
          "el => window.getComputedStyle(el).backgroundColor !== 'transparent'",
          true)));
}

IN_PROC_BROWSER_TEST_F(WebUIOmniboxSimplificationInteractiveTest,
                       OblongShapeApplied) {
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kOblongStyleApplied);
  StateChange style_applied;
  style_applied.event = kOblongStyleApplied;
  style_applied.where = kClassicContextMenu;
  style_applied.test_function =
      "(el) => el && window.getComputedStyle(el).borderRadius === \"100px\"";

  RunTestSequence(
      SetAimEligibleResponse(),
      AddInstrumentedTab(kNewTab, chrome::ChromeUINewTabURLAsGURL()),
      SeedSearchboxResult("a"), FocusOmnibox(),
      EnterText(kOmniboxElementId, u"a"), WaitForClassicPopupReady(),
      InAnyContext(WaitForOmniboxAimStateReady(kClassicPopupWebView)),
      InAnyContext(
          WaitForElementToRender(kClassicPopupWebView, kClassicContextMenu)),
      InAnyContext(WaitForStateChange(kClassicPopupWebView, style_applied)));
}

