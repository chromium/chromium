// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>

#include "base/callback_list.h"
#include "base/check_deref.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/json/string_escape.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "base/timer/timer.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/background/glic/glic_background_mode_manager.h"
#include "chrome/browser/background/glic/glic_launcher_configuration.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/glic/browser_ui/glic_selection_widget.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_selection_observer.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/selection/explain_suggestion.h"
#include "chrome/browser/glic/selection/explain_suggestion_fre.h"
#include "chrome/browser/glic/selection/selection_overlay_controller.h"
#include "chrome/browser/glic/selection/selection_suggestion.h"
#include "chrome/browser/glic/test_support/interactive_glic_test.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/lens/google_search_prompt_endpoint.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/selection/features.h"
#include "chrome/browser/selection/metrics_logger.h"
#include "chrome/browser/selection/suggestion_service.h"
#include "chrome/browser/selection/suggestion_tool.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/lens/lens_preselection_bubble.h"
#include "chrome/browser/ui/tabs/split_tab_menu_model.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/toasts/toast_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_view.h"
#include "chrome/browser/ui/views/test/split_view_interactive_test_mixin.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/content/browser/no_response_ai_page_content_agent.h"
#include "components/optimization_guide/core/feature_registry/feature_keys.h"
#include "components/optimization_guide/core/hints/optimization_metadata.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/features/quick_answers.pb.h"
#include "components/optimization_guide/proto/features/smart_selection_suggestions.pb.h"
#include "components/optimization_guide/proto/hints.pb.h"
#include "components/optimization_guide/proto/quick_answers_metadata.pb.h"
#include "components/page_content_annotations/content/page_context_fetcher_options.h"
#include "components/prefs/pref_service.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "ui/actions/actions.h"
#include "ui/base/accelerators/global_accelerator_listener/global_accelerator_listener.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/shell.h"
#include "chromeos/constants/chromeos_features.h"
#endif

namespace glic {

namespace {

views::View* GetOverlayView(content::WebContents* tab_contents) {
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab_contents);
  if (!controller) {
    return nullptr;
  }
  return controller->GetOverlayViewForTesting();
}

views::View* GetOverlayView(BrowserWindowInterface* browser, int index) {
  auto* tab_contents = browser->tab_strip_model()->GetWebContentsAt(index);
  if (!tab_contents) {
    return nullptr;
  }
  return GetOverlayView(tab_contents);
}

class ActiveTabObserver : public TabStripModelObserver,
                          public ui::test::StateObserver<bool> {
 public:
  explicit ActiveTabObserver(TabStripModel* tab_strip_model)
      : tab_strip_model_(tab_strip_model) {
    tab_strip_model_->AddObserver(this);
  }

  ~ActiveTabObserver() override { tab_strip_model_->RemoveObserver(this); }

  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    if (selection.active_tab_changed() ||
        change.type() == TabStripModelChange::kMoved) {
      OnStateObserverStateChanged(true);
    }
  }

 private:
  raw_ptr<TabStripModel> tab_strip_model_;
};

DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ActiveTabObserver, kActiveTabChanged);

// Waits for `PrimaryMainFrameWasResized` to settle, matching
// `StabilizationTask` in `glic_invoke_task.cc`. A resize dismisses the small
// chip and nothing brings it back, and initial window setup or opening the side
// panel can land its tab-contents resize after the test selects text (seen on
// Mac).
class TabResizeSettledObserver : public content::WebContentsObserver,
                                 public ui::test::StateObserver<bool> {
 public:
  explicit TabResizeSettledObserver(content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents) {
    ResetTimer();
  }

  void PrimaryMainFrameWasResized(bool width_changed) override { ResetTimer(); }

 private:
  void ResetTimer() {
    timer_.Start(
        FROM_HERE, base::Milliseconds(300),
        base::BindOnce(&TabResizeSettledObserver::OnStateObserverStateChanged,
                       base::Unretained(this), true));
  }

  base::OneShotTimer timer_;
};

DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(TabResizeSettledObserver,
                                    kTabResizeSettled);

class SelectionOverlayInteractiveTest : public test::InteractiveGlicTest {
 public:
  SelectionOverlayInteractiveTest() {
    scoped_feature_list_.InitWithFeatures(
        {::features::kGlicCaptureRegion,
         // Only supports multi-instance mode for now.
         ::features::kGlicMultiInstance},
        {});
  }
  ~SelectionOverlayInteractiveTest() override = default;

  void SetUpOnMainThread() override {
    test::InteractiveGlicTest::SetUpOnMainThread();
    // Tests are about the overlay, not the FRE before the first Explain
    // answer. The FRE tests opt back in.
    SetFreAccepted(true);
  }

  void SetFreAccepted(bool accepted) {
    browser()->GetProfile()->GetPrefs()->SetBoolean(
        prefs::kGlicQuickAnswersFreAccepted, accepted);
  }

  auto GetPointWithOffset(int x, int y) {
    return base::BindLambdaForTesting([this, x, y](ui::TrackedElement* el) {
      auto* view = AsView<views::View>(el);
      return view->GetBoundsInScreen().origin() + gfx::Vector2d(x, y);
    });
  }

  auto GetOverlayVisibilityAt(int index) {
    return base::BindLambdaForTesting([this, index]() {
      auto* overlay_view = GetOverlayView(browser(), index);
      return overlay_view && overlay_view->GetVisible();
    });
  }

  auto CheckOverlayBoundsMatchContents(int index) {
    return CheckResult(
        base::BindLambdaForTesting([this, index]() {
          auto* tab_contents =
              browser()->tab_strip_model()->GetWebContentsAt(index);
          auto* overlay_view = GetOverlayView(tab_contents);
          auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
          auto* contents_container =
              browser_view->GetContentsContainerViewFor(tab_contents);
          if (!overlay_view || !contents_container) {
            return false;
          }
          auto* contents_view = contents_container->contents_view();
          return contents_view && overlay_view->GetBoundsInScreen() ==
                                      contents_view->GetBoundsInScreen();
        }),
        true);
  }

  auto CheckOverlayRoundedCorners(int index,
                                  const gfx::RoundedCornersF& expected_radii) {
    return CheckResult(
        base::BindLambdaForTesting([this, index]() {
          auto* tab_contents =
              browser()->tab_strip_model()->GetWebContentsAt(index);
          auto* overlay_view = GetOverlayView(tab_contents);
          if (!overlay_view || !overlay_view->layer()) {
            return gfx::RoundedCornersF();
          }
          return overlay_view->layer()->rounded_corner_radii();
        }),
        expected_radii);
  }

  GURL GetEmptyDocURL() const {
    return embedded_test_server()->GetURL("/empty.html");
  }

  SelectionOverlayController* GetController() {
    return SelectionOverlayController::FromTabWebContents(
        browser()->tab_strip_model()->GetActiveWebContents());
  }

  void ShowWithSelection(selection::InteractionOptionsPtr options) {
    content::WebContents* web_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    auto* controller = GetController();
    ASSERT_TRUE(controller);
    gfx::Rect view_bounds = web_contents->GetViewBounds();
    controller->ShowWithSelection(
        web_contents->GetPrimaryMainFrame(),
        gfx::Rect(view_bounds.x() + 10, view_bounds.y() + 10, 100, 50),
        std::move(options), ::selection::EntryPoint::kContextMenuText);
  }

  void ShowWithImageSelection(selection::InteractionOptionsPtr options) {
    content::WebContents* web_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    auto* controller = GetController();
    ASSERT_TRUE(controller);
    gfx::Rect view_bounds = web_contents->GetViewBounds();
    controller->ShowWithSelection(
        web_contents->GetPrimaryMainFrame(),
        gfx::Rect(view_bounds.x() + 10, view_bounds.y() + 10, 100, 50),
        std::move(options), ::selection::EntryPoint::kContextMenuImage);
  }

  auto LoadPageAndWaitForPaint(ui::ElementIdentifier tab) {
    return Steps(InstrumentTab(tab),
                 NavigateWebContents(
                     tab, embedded_test_server()->GetURL("/title2.html")),
                 WaitForWebContentsPainted(tab));
  }

  auto WaitForPageContext(ui::ElementIdentifier overlay_contents) {
    return WaitForJsResultAt(
        overlay_contents, {"selection-overlay-app", "glic-selection-overlay"},
        "el => el.pageContextReceived");
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class SelectionOverlayInteractiveTestWithPolyline
    : public SelectionOverlayInteractiveTest {
 public:
  SelectionOverlayInteractiveTestWithPolyline() {
    feature_list_.InitAndEnableFeature(features::kGlicRegionSelectionLine);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class SelectionOverlayInteractiveTestWithTouchPolyline
    : public SelectionOverlayInteractiveTest {
 public:
  SelectionOverlayInteractiveTestWithTouchPolyline() {
    feature_list_.InitWithFeatures({features::kGlicRegionSelectionLineForTouch},
                                   {features::kGlicRegionSelectionLine});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

namespace {

class FakePromptSuggestionTool : public ::selection::SuggestionTool {
 public:
  explicit FakePromptSuggestionTool(tabs::TabInterface* tab) : tab_(tab) {
    QueueServerResponse();
  }
  ~FakePromptSuggestionTool() override = default;

  ToolId GetToolId() const override {
    return optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME;
  }
  bool IsAllowedForEndpoint(
      ::selection::mojom::PromptEndpointId) const override {
    return true;
  }

  std::unique_ptr<::selection::Suggestion> CreateSuggestion(
      const ::selection::PageContextWithSelection& context,
      const optimization_guide::proto::SmartSelectionSuggestion&
          server_suggestion) override {
    QueueServerResponse();
    return std::make_unique<SelectionSuggestion>(
        *tab_, base::UTF8ToUTF16(server_suggestion.label()),
        server_suggestion.label() == "Ask Gemini" ? std::string()
                                                  : server_suggestion.label());
  }

 private:
  void QueueServerResponse() {
    optimization_guide::proto::SmartSelectionSuggestionsResponse response;
    auto* s1 = response.add_suggestions();
    s1->set_tool(
        optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
    s1->set_label("Summarize");
    auto* s2 = response.add_suggestions();
    s2->set_tool(
        optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
    s2->set_label("Ask Gemini");
    optimization_guide::proto::Any any;
    any.set_value(response.SerializeAsString());
    any.set_type_url(
        base::StrCat({"type.googleapis.com/", response.GetTypeName()}));
    OptimizationGuideKeyedServiceFactory::GetForProfile(tab_->GetProfile())
        ->AddExecutionResultForTesting(
            optimization_guide::ModelBasedCapabilityKey::
                kSmartSelectionSuggestions,
            optimization_guide::OptimizationGuideModelExecutionResult(
                std::move(any), nullptr));
  }

  raw_ptr<tabs::TabInterface> tab_;
};

}  // namespace

class SelectionOverlayInteractiveTestWithPrompt
    : public SelectionOverlayInteractiveTest {
 public:
  SelectionOverlayInteractiveTestWithPrompt() {
    feature_list_.InitWithFeatures(
        {features::kGlicSelectionOverlayPromptBox,
         ::selection::kSmartSelectionServerSuggestions},
        {});
  }

  void SetUpOnMainThread() override {
    SelectionOverlayInteractiveTest::SetUpOnMainThread();
    tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
    fake_tool_ = std::make_unique<FakePromptSuggestionTool>(tab);
    if (auto* service = ::selection::SuggestionService::From(tab)) {
      service->RegisterTool(fake_tool_.get());
    }
  }

  void TearDownOnMainThread() override {
    tabs::TabInterface* tab = browser()->tab_strip_model()->GetTabAtIndex(0);
    if (tab && fake_tool_) {
      if (auto* service = ::selection::SuggestionService::From(tab)) {
        service->UnregisterTool(fake_tool_.get());
      }
    }
    fake_tool_.reset();
    SelectionOverlayInteractiveTest::TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<FakePromptSuggestionTool> fake_tool_;
};

class SelectionOverlayInteractiveTestWithSplitView
    : public SplitViewInteractiveTestMixin<SelectionOverlayInteractiveTest> {
 public:
  SelectionOverlayInteractiveTestWithSplitView() = default;
  ~SelectionOverlayInteractiveTestWithSplitView() override = default;

  const std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures()
      override {
    std::vector<base::test::FeatureRefAndParams> features;
    features.push_back({::features::kInitialWebUI, {}});
    features.push_back({::features::kWebUIReloadButton, {}});
    features.push_back({::features::kWebUISplitTabsButton, {}});
    return features;
  }
};

class SelectionOverlayInteractiveTestWithTextSelection
    : public SelectionOverlayInteractiveTest {
 public:
  SelectionOverlayInteractiveTestWithTextSelection() {
    // The inline cue widget is not needed to pre-select the text selection.
    feature_list_.InitWithFeatures({::features::kGlicSelectionSmallChip},
                                   {::features::kGlicSelectionPrompt});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest, SmokeTest) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      OpenGlic(),
      // captureRegionBtn of the test client calls `captureRegion()` on the glic
      // API.
      ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      // glic-selection-overlay is expected to be displayed.
      WaitForElementVisible(kOverlayWebContentsId, {"selection-overlay-app",
                                                    "glic-selection-overlay"}),
      WaitForShow(kLensPreselectionBubbleElementId));
}

// Starting a capture session while text is selected highlights the text in the
// overlay, without sending a duplicate screenshot region to the web client on
// top of `GlicSelectionObserver`'s text selection (b:575500214).
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithTextSelection,
                       PreSelectedTextNotSyncedAsRegion) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kHasSelectionBounds);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kHasPageContext);

  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};

  RunTestSequence(
      InstrumentTab(kActiveTab),
      NavigateWebContents(kActiveTab,
                          embedded_test_server()->GetURL("/title2.html")),
      // Focus the page so that the text selection is reported.
      WaitForWebContentsPainted(kActiveTab),
      MoveMouseTo(kActiveTab, DeepQuery{"body"}), ClickMouse(), Do([this]() {
        browser()->tab_strip_model()->GetActiveWebContents()->SelectAll();
      }),
      PollState(
          kHasSelectionBounds,
          [this]() {
            auto* selection_observer = GlicSelectionObserver::From(
                browser()->tab_strip_model()->GetActiveTab());
            return selection_observer &&
                   selection_observer->GetCurrentSelectionBounds().has_value();
          }),
      WaitForState(kHasSelectionBounds, true), OpenGlic(),
      WaitForJsResultAt(kGlicContentsElementId,
                        DeepQuery{"#additionalContextResult"},
                        "el => el.innerText.includes("
                        "'MIME Type: application/x-glic-selection')"),
      ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.selectedRegions.length === 1"),
      PollState(kHasPageContext,
                [this]() {
                  return GetController() &&
                         GetController()->HasPageContextForTesting();
                }),
      WaitForState(kHasPageContext, true),
      CheckJsResultAt(kGlicContentsElementId,
                      DeepQuery{"#additionalContextResult"},
                      "el => !el.innerText.includes('Region: ')"));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       ShowWithSelectionSendsInteractionOptions) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kOverlay = {"selection-overlay-app",
                              "glic-selection-overlay"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithSelection(selection::InteractionOptions::New(
            /*hide_handles=*/false, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kOverlay,
                        "el => !el.hideHandles && el.skipIntroAnimation"));
}

// The overlay learns whether the Glic side panel is showing when the session
// starts, and again when the panel opens mid-session.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       SidePanelOpenFollowsPanel) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kOverlay = {"selection-overlay-app",
                              "glic-selection-overlay"};
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};

  RunTestSequence(LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
                    ShowWithSelection(selection::InteractionOptions::New(
                        /*hide_handles=*/true, /*skip_intro_animation=*/true));
                  }),
                  WaitForShow(OverlayBaseController::kOverlayId),
                  InstrumentNonTabWebView(kOverlayWebContentsId,
                                          OverlayBaseController::kOverlayId),
                  // Started with the panel closed. The region is sent after
                  // the initial value, so this is not just the default.
                  WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                                    "el => el.selectedRegions.length === 1"),
                  CheckJsResultAt(kOverlayWebContentsId, kOverlay,
                                  "el => el.sidePanelOpen === false"),
                  // The panel opens mid-session.
                  OpenGlic(),
                  WaitForJsResultAt(kOverlayWebContentsId, kOverlay,
                                    "el => el.sidePanelOpen === true"),
                  // Closing the panel closes the overlay with it, whichever
                  // way the session started (`GlicSidePanelUi::Close()`).
                  ToggleGlicWindow(GlicWindowMode::kAttached),
                  InAnyContext(WaitForHide(kGlicHostElementId)),
                  WaitForHide(OverlayBaseController::kOverlayId));
}

// Selects a region before the page context is ready. The region must reach the
// web client once the context arrives, not get dropped.
//
// Show() starts the page context fetch, which is async. Calling AdjustRegion()
// in the same step, before the run loop gets to run, guarantees the region is
// selected while the fetch is still in flight. Don't split the two calls into
// separate steps.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       RegionSelectedBeforeContextReachesClient) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};

  RunTestSequence(
      // Open the panel first so the tab has a Glic instance to send to.
      LoadPageAndWaitForPaint(kActiveTab), OpenGlic(), Do([this]() {
        SelectionOverlayController* controller = GetController();
        controller->Show(/*options=*/nullptr,
                         ::selection::EntryPoint::kKeyboardShortcut);
        static_cast<selection::SelectionOverlayPageHandler*>(controller)
            ->AdjustRegion(selection::SelectedRegion::New(
                               base::UnguessableToken::Create(),
                               selection::RegionShape::NewRect(
                                   gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f))),
                           /*is_using_keyboard=*/true);
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.selectedRegions.length === 1"),
      // Times out if the region was dropped instead of deferred.
      WaitForJsResultAt(kGlicContentsElementId, {"#additionalContextResult"},
                        "el => el.innerText.includes('Tab Context: present') "
                        "&& el.innerText.includes('Region: ')"));
}

// Nothing carries over from a closed session to the next one: the next
// session starts with its own interaction options and no regions.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       ClosedSessionStateDoesNotCarryOver) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFirstOverlayWebContentsId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSecondOverlayWebContentsId);
  const DeepQuery kOverlayApp = {"selection-overlay-app"};
  const DeepQuery kOverlay = {"selection-overlay-app",
                              "glic-selection-overlay"};
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kFirstOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kFirstOverlayWebContentsId, kRenderer,
                        "el => el.selectedRegions.length === 1"),
      CheckJsResultAt(kFirstOverlayWebContentsId, kOverlay,
                      "el => el.hideHandles && el.skipIntroAnimation"),
      Do([this]() { GetController()->Close(); }),
      WaitForHide(OverlayBaseController::kOverlayId),
      // A plain session: default options, no pre-selected region.
      Do([this]() {
        GetController()->Show(/*options=*/nullptr,
                              ::selection::EntryPoint::kKeyboardShortcut);
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kSecondOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      // The options are sent before the screenshot, so once the screenshot is
      // here the checks below see the session's options, not the defaults.
      WaitForJsResultAt(kSecondOverlayWebContentsId, kOverlayApp,
                        "el => el.getScreenshotForTesting() !== null"),
      CheckJsResultAt(kSecondOverlayWebContentsId, kOverlay,
                      "el => !el.hideHandles && !el.skipIntroAnimation"),
      CheckJsResultAt(kSecondOverlayWebContentsId, kRenderer,
                      "el => el.selectedRegions.length === 0"),
      CheckResult(
          [this]() { return GetController()->GetSelectedRegionCount(); }, 0u));
}

// Opening the panel in the middle of a session started from the page hands
// the session to the panel. The web client starts a capture for it (the test
// client answers the capture-region invoke by clicking its capture button),
// gets the regions selected so far, and the overlay stays up.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       PanelOpenedMidSessionGetsRegions) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};
  const DeepQuery kCaptureButton = {"#captureRegionBtn"};
  const DeepQuery kCaptureResults = {"#captureRegionResultList"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithImageSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.selectedRegions.length === 1"),
      OpenGlic(),
      WaitForJsResultAt(kGlicContentsElementId, {"#additionalContextResult"},
                        "el => el.innerText.includes('Region: ')"),
      // The capture was accepted: the test client's button is still in its
      // capturing state, and no error was reported to it.
      CheckJsResultAt(kGlicContentsElementId, kCaptureButton,
                      "el => el.hasAttribute('pressed')"),
      CheckJsResultAt(kGlicContentsElementId, kCaptureResults,
                      "el => !el.innerText.includes('Error')"),
      CheckJsResultAt(kOverlayWebContentsId, kRenderer,
                      "el => el.selectedRegions.length === 1"),
      CheckResult([this]() { return GetController()->state(); },
                  OverlayBaseController::State::kOverlay));
}

// A text session started with the panel open is handed off right away, so the
// panel's capture button shows it, but the text bounds aren't sent as a region:
// `GlicSelectionObserver` sends the text (b:575500214). Drawing a region sends
// only that region, and deleting it sends the empty list to clear its chip.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       TextSessionWithPanelOpenHandedOff) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};
  const DeepQuery kCaptureButton = {"#captureRegionBtn"};
  const DeepQuery kContextResult = {"#additionalContextResult"};
  const base::UnguessableToken region_id = base::UnguessableToken::Create();

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), OpenGlic(), Do([this]() {
        ShowWithSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.selectedRegions.length === 1"),
      WaitForJsResultAt(kGlicContentsElementId, kCaptureButton,
                        "el => el.hasAttribute('pressed')"),
      WaitForPageContext(kOverlayWebContentsId), Do([this, region_id]() {
        static_cast<selection::SelectionOverlayPageHandler*>(GetController())
            ->AdjustRegion(
                selection::SelectedRegion::New(
                    region_id, selection::RegionShape::NewRect(
                                   gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f))),
                /*is_using_keyboard=*/true);
      }),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.selectedRegions.length === 2"),
      WaitForJsResultAt(kGlicContentsElementId, kContextResult,
                        "el => el.innerText.includes('Region: ')"),
      CheckJsResultAt(kGlicContentsElementId, kContextResult,
                      "el => el.innerText.split('Region: ').length === 2"),
      CheckJsResultAt(kGlicContentsElementId, kContextResult,
                      "el => el.innerText.split('Tab Context: present')"
                      ".length === 2"),
      Do([this, region_id]() {
        static_cast<selection::SelectionOverlayPageHandler*>(GetController())
            ->DeleteRegion(region_id, /*is_using_keyboard=*/true);
      }),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.selectedRegions.length === 1"),
      WaitForJsResultAt(kGlicContentsElementId, kContextResult,
                        "el => el.innerText.split('Tab Context: present')"
                        ".length === 3"),
      CheckJsResultAt(kGlicContentsElementId, kContextResult,
                      "el => el.innerText.split('Region: ').length === 2"),
      CheckResult([this]() { return GetController()->state(); },
                  OverlayBaseController::State::kOverlay));
}

// Opening the panel mid-session on a text selection hands the session off, so
// the panel's capture button shows it, but doesn't send the text bounds as a
// region: `GlicSelectionObserver` sends the text (b:575500214).
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       TextSessionHandedOffWhenPanelOpensMidSession) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};
  const DeepQuery kCaptureButton = {"#captureRegionBtn"};
  const DeepQuery kContextResult = {"#additionalContextResult"};

  RunTestSequence(LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
                    ShowWithSelection(selection::InteractionOptions::New(
                        /*hide_handles=*/true, /*skip_intro_animation=*/true));
                  }),
                  WaitForShow(OverlayBaseController::kOverlayId),
                  InstrumentNonTabWebView(kOverlayWebContentsId,
                                          OverlayBaseController::kOverlayId),
                  WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                                    "el => el.selectedRegions.length === 1"),
                  OpenGlic(),
                  WaitForJsResultAt(kGlicContentsElementId, kCaptureButton,
                                    "el => el.hasAttribute('pressed')"),
                  // Draw a region so the panel gets exactly one context; an
                  // earlier text region or empty list would add another.
                  WaitForPageContext(kOverlayWebContentsId), Do([this]() {
                    static_cast<selection::SelectionOverlayPageHandler*>(
                        GetController())
                        ->AdjustRegion(
                            selection::SelectedRegion::New(
                                base::UnguessableToken::Create(),
                                selection::RegionShape::NewRect(
                                    gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f))),
                            /*is_using_keyboard=*/true);
                  }),
                  WaitForJsResultAt(kGlicContentsElementId, kContextResult,
                                    "el => el.innerText.includes('Region: ')"),
                  CheckJsResultAt(kGlicContentsElementId, kContextResult,
                                  "el => el.innerText.split('Region: ')"
                                  ".length === 2"),
                  CheckJsResultAt(kGlicContentsElementId, kContextResult,
                                  "el => el.innerText.split('Tab Context: "
                                  "present').length === 2"),
                  CheckResult([this]() { return GetController()->state(); },
                              OverlayBaseController::State::kOverlay));
}

// A session without a selection is handed off right away when the panel is
// already open. The context menu starts a page session without checking the
// panel, so this is how it reaches the panel.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       SessionStartedWithPanelOpenGetsHandedOff) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kCaptureButton = {"#captureRegionBtn"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), OpenGlic(), Do([this]() {
        GetController()->Show(/*options=*/nullptr,
                              ::selection::EntryPoint::kContextMenuPage);
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kGlicContentsElementId, kCaptureButton,
                        "el => el.hasAttribute('pressed')"),
      // The overlay WebUI gets the screenshot once it's initialized.
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      CheckResult([this]() { return GetController()->state(); },
                  OverlayBaseController::State::kOverlay));
}

// Handing over a session that has no regions yet sends the panel nothing.
// The panel takes the session (its capture button is pressed) and hears about
// regions only once the user draws one: the first thing it receives is the
// context with that region, and nothing before it.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       PanelOpenedMidEmptySessionGetsNothing) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kOverlayApp = {"selection-overlay-app"};
  const DeepQuery kCaptureButton = {"#captureRegionBtn"};
  const DeepQuery kContextResult = {"#additionalContextResult"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        GetController()->Show(/*options=*/nullptr,
                              ::selection::EntryPoint::kKeyboardShortcut);
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kOverlayApp,
                        "el => el.getScreenshotForTesting() !== null"),
      OpenGlic(),
      WaitForJsResultAt(kGlicContentsElementId, kCaptureButton,
                        "el => el.hasAttribute('pressed')"),
      CheckJsResultAt(kGlicContentsElementId, kContextResult,
                      "el => el.innerText.trim() === ''"),
      // Now draw a region. The panel's first message is the one with it.
      Do([this]() {
        static_cast<selection::SelectionOverlayPageHandler*>(GetController())
            ->AdjustRegion(selection::SelectedRegion::New(
                               base::UnguessableToken::Create(),
                               selection::RegionShape::NewRect(
                                   gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f))),
                           /*is_using_keyboard=*/true);
      }),
      WaitForJsResultAt(kGlicContentsElementId, kContextResult,
                        "el => el.innerText.includes('Region: ')"),
      CheckJsResultAt(kGlicContentsElementId, kContextResult,
                      "el => el.innerText.split('Tab Context: present')"
                      ".length === 2"));
}

// A region that doesn't fit the screenshot isn't sent to the panel, and
// without any valid region the panel gets nothing: no screenshot without
// chips.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       PanelGetsNothingWithoutValidRegion) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kOverlayApp = {"selection-overlay-app"};
  const DeepQuery kCaptureButton = {"#captureRegionBtn"};
  const DeepQuery kContextResult = {"#additionalContextResult"};
  const base::UnguessableToken region_id = base::UnguessableToken::Create();
  auto adjust_region = [this, region_id](const gfx::RectF& rect) {
    static_cast<selection::SelectionOverlayPageHandler*>(GetController())
        ->AdjustRegion(selection::SelectedRegion::New(
                           region_id, selection::RegionShape::NewRect(rect)),
                       /*is_using_keyboard=*/true);
  };

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        GetController()->Show(/*options=*/nullptr,
                              ::selection::EntryPoint::kKeyboardShortcut);
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kOverlayApp,
                        "el => el.getScreenshotForTesting() !== null"),
      OpenGlic(),
      WaitForJsResultAt(kGlicContentsElementId, kCaptureButton,
                        "el => el.hasAttribute('pressed')"),
      // Once the panel has a region, the page context is here and every
      // adjustment is sent right away.
      Do([&]() { adjust_region(gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f)); }),
      WaitForJsResultAt(kGlicContentsElementId, kContextResult,
                        "el => el.innerText.includes('Region: ')"),
      // Move the region off the screenshot, then back.
      Do([&]() {
        adjust_region(gfx::RectF(1.5f, 1.5f, 0.2f, 0.2f));
        adjust_region(gfx::RectF(0.4f, 0.4f, 0.2f, 0.2f));
      }),
      WaitForJsResultAt(kGlicContentsElementId, kContextResult,
                        "el => el.innerText.split('Region: ').length === 3"),
      // Two contexts, both with a region; none for the invalid one.
      CheckJsResultAt(kGlicContentsElementId, kContextResult,
                      "el => el.innerText.split('Tab Context: present')"
                      ".length === 3"));
}

namespace {

// The test client holds a capture-region hotkey invoke until the test clicks
// `#releaseCaptureRegionHotkey`, which then starts the capture and completes
// the invoke. See `hold_capture_region_hotkey` in the test client.
class SelectionOverlayInteractiveTestWithHeldHandoff
    : public SelectionOverlayInteractiveTest {
 public:
  SelectionOverlayInteractiveTestWithHeldHandoff() {
    AddMockGlicQueryParam("hold_capture_region_hotkey");
  }
};

}  // namespace

// If the session closes after the panel was asked to take it over but before
// the web client answers, the answer must not start a new session: the user
// dismissed the overlay. The test client holds its answer until told, so the
// close is guaranteed to land in between. Afterwards a capture the user asks
// for still works: the request didn't leave anything behind.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithHeldHandoff,
                       SessionClosedBeforePanelAnswersStaysClosed) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};
  const DeepQuery kCaptureButton = {"#captureRegionBtn"};
  const DeepQuery kCaptureResults = {"#captureRegionResultList"};
  const DeepQuery kReleaseButton = {"#releaseCaptureRegionHotkey"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithImageSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.selectedRegions.length === 1"),
      OpenGlic(),
      // The browser asked the client to take the session over; the client is
      // holding its answer.
      WaitForJsResultAt(kGlicContentsElementId, kReleaseButton,
                        "el => !el.disabled"),
      Do([this]() {
        GetController()->Close(
            SelectionOverlayController::CloseReason::kEscapeKeyPress);
      }),
      WaitForHide(OverlayBaseController::kOverlayId),
      // The answer arrives for a session that is gone: rejected, and the
      // client's capture button goes back to idle.
      ClickMockGlicElement(kReleaseButton),
      WaitForJsResultAt(kGlicContentsElementId, kCaptureResults,
                        "el => el.innerText.includes('Error')"),
      CheckJsResultAt(kGlicContentsElementId, kCaptureButton,
                      "el => !el.hasAttribute('pressed')"),
      CheckResult([this]() { return GetController()->state(); },
                  OverlayBaseController::State::kOff),
      // A capture the user asks for now starts a session as usual.
      ClickMockGlicElement(kCaptureButton),
      WaitForShow(OverlayBaseController::kOverlayId));
}

// If the tab leaves the foreground before the web client answers the hand-off
// invoke, `CaptureRegion()` rejects the answer (`kNoFocusableTab`) without
// adopting the session. Completing the invoke must clear
// `handoff_to_panel_pending` so that bringing the tab (and its side panel) back
// retries the hand-off.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithHeldHandoff,
                       FailedHandoffRetriesWhenPanelShownAgain) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};
  const DeepQuery kCaptureButton = {"#captureRegionBtn"};
  const DeepQuery kReleaseButton = {"#releaseCaptureRegionHotkey"};

  RunTestSequence(
      Do([this]() {
        chrome::AddTabAt(browser(), GetEmptyDocURL(), -1, false);
      }),
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithImageSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.selectedRegions.length === 1"),
      OpenGlic(),
      WaitForJsResultAt(kGlicContentsElementId, kReleaseButton,
                        "el => !el.disabled"),
      // Background tab 0 before the client answers: `CaptureRegion()` fails
      // without adopting the session, and the invoke finishes. While tab 0's
      // side panel is hidden, `kGlicContentsElementId` is not in the element
      // tracker, so drive the guest frame directly.
      Do([this]() { browser()->tab_strip_model()->ActivateTabAt(1); }),
      Check([this]() -> bool {
        return content::ExecJs(
            FindGlicGuestMainFrame(),
            "document.querySelector('#releaseCaptureRegionHotkey').click()");
      }),
      WaitUntil(
          [this]() {
            return content::EvalJs(
                       FindGlicGuestMainFrame(),
                       "document.querySelector('#captureRegionResultList')"
                       ".innerText.includes('Error')")
                           .ExtractBool()
                       ? "error"
                       : "waiting";
          },
          "error"),
      // Returning to tab 0 shows its panel again and retries the hand-off.
      Do([this]() { browser()->tab_strip_model()->ActivateTabAt(0); }),
      WaitForAndInstrumentGlic(GlicInstrumentMode::kHostAndContents),
      WaitForJsResultAt(kGlicContentsElementId, kReleaseButton,
                        "el => !el.disabled"),
      ClickMockGlicElement(kReleaseButton),
      WaitForJsResultAt(kGlicContentsElementId, {"#additionalContextResult"},
                        "el => el.innerText.includes('Region: ')"),
      CheckJsResultAt(kGlicContentsElementId, kCaptureButton,
                      "el => el.hasAttribute('pressed')"));
}

// A session with a pre-selected region opens directly in the post-selection
// state, without the intro border glow.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       ShowWithSelectionSkipsBorderGlow) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kOverlay = {"selection-overlay-app",
                              "glic-selection-overlay"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kOverlay,
                        "el => el.skipIntroAnimation && "
                        "getComputedStyle(el.shadowRoot.querySelector("
                        "'#overlayBorderGlow')).visibility === 'hidden' && "
                        "el.shadowRoot.querySelector('#regionSelectionLayer')"
                        ".hasAttribute('has-selected') && "
                        "el.shadowRoot.querySelector('#regionSelectionLayer')"
                        ".hasAttribute('skip-scrim-transition')"));
}

// Drawing a new region clears the pre-selected region, which restores the
// normal border glow and scrim behavior.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       ShowWithSelectionNewDragRestoresDefaultState) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kOverlay = {"selection-overlay-app",
                              "glic-selection-overlay"};
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), OpenGlic(), Do([this]() {
        ShowWithSelection(selection::InteractionOptions::New(
            /*hide_handles=*/false, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(
          kOverlayWebContentsId, kOverlay,
          "el => el.isScreenshotRendered && el.selectionOverlayRect.width > 0 "
          "&& el.selectionOverlayRect.height > 0 && el.skipIntroAnimation"),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.hasSelection()"),
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(300, 300)),
      DragMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(400, 400)),
      WaitForJsResultAt(kOverlayWebContentsId, kOverlay,
                        "el => !el.skipIntroAnimation && "
                        "getComputedStyle(el.shadowRoot.querySelector("
                        "'#overlayBorderGlow')).visibility === 'visible' && "
                        "!el.shadowRoot.querySelector('#regionSelectionLayer')"
                        ".hasAttribute('skip-scrim-transition')"));
}

// With a selection and the side panel closed, the overlay shows the normal
// cursor and a background click dismisses it instead of drawing a new region.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       SelectionWithSidePanelClosedClickDismissesOverlay) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kOverlay = {"selection-overlay-app",
                              "glic-selection-overlay"};
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithSelection(selection::InteractionOptions::New(
            /*hide_handles=*/false, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(
          kOverlayWebContentsId, kOverlay,
          "el => el.isScreenshotRendered && el.selectionOverlayRect.width > 0 "
          "&& el.selectionOverlayRect.height > 0"),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.hasSelection()"),
      WaitForJsResultAt(
          kOverlayWebContentsId, kOverlay,
          "el => getComputedStyle(el.shadowRoot.querySelector("
          "'#selectionOverlay')).cursor === 'default' && "
          "getComputedStyle(el.shadowRoot.querySelector('#cursor'))"
          ".visibility === 'hidden'"),
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(300, 300)),
      ClickMouse(), WaitForHide(OverlayBaseController::kOverlayId));
}

// With a selection and the side panel closed, a background drag dismisses the
// overlay instead of drawing a new region.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       SelectionWithSidePanelClosedDragDismissesOverlay) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kOverlay = {"selection-overlay-app",
                              "glic-selection-overlay"};
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithSelection(selection::InteractionOptions::New(
            /*hide_handles=*/false, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(
          kOverlayWebContentsId, kOverlay,
          "el => el.isScreenshotRendered && el.selectionOverlayRect.width > 0 "
          "&& el.selectionOverlayRect.height > 0"),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.hasSelection()"),
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(300, 300)),
      DragMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(400, 400)),
      WaitForHide(OverlayBaseController::kOverlayId));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       ShowWithSelectionHidesHandles) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};

  RunTestSequence(LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
                    ShowWithSelection(selection::InteractionOptions::New(
                        /*hide_handles=*/true, /*skip_intro_animation=*/true));
                  }),
                  WaitForShow(OverlayBaseController::kOverlayId),
                  InstrumentNonTabWebView(kOverlayWebContentsId,
                                          OverlayBaseController::kOverlayId),
                  WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                                    "el => el.hasAttribute('hide-handles')"));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       OverlayHiddenOnBackgroundedTab) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      Do([this]() { chrome::AddTabAt(browser(), GetEmptyDocURL(), -1, true); }),
      Do([this]() { browser()->tab_strip_model()->ActivateTabAt(0); }),
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      CheckResult(GetOverlayVisibilityAt(0), true),
      Do([this]() { browser()->tab_strip_model()->ActivateTabAt(1); }),
      CheckResult(GetOverlayVisibilityAt(0), false),
      Do([this]() { browser()->tab_strip_model()->ActivateTabAt(0); }),
      CheckResult(GetOverlayVisibilityAt(0), true));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       OverlayAttachToCorrectContainerInSplitView) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      Do([this]() {
        chrome::AddTabAt(browser(), GetEmptyDocURL(), -1, true);
        browser()->tab_strip_model()->AddToNewSplit(
            {0}, split_tabs::SplitTabVisualData(),
            split_tabs::SplitTabCreatedSource::kToolbarButton);
        int last_index = browser()->tab_strip_model()->count() - 1;
        browser()->tab_strip_model()->ActivateTabAt(last_index);
        TrackGlicInstanceWithTabIndex(last_index);
      }),
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      // Verify that the overlay is in the correct container.
      CheckResult(
          [this]() {
            auto* active_contents =
                browser()->tab_strip_model()->GetActiveWebContents();
            if (!active_contents) {
              return false;
            }
            EXPECT_EQ(active_contents->GetURL(), GetEmptyDocURL());
            return GetOverlayView(active_contents) != nullptr;
          },
          true));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest, MultiRegionSelection) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  const DeepQuery kOverlayApp = {"selection-overlay-app"};
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};
  const DeepQuery kStaticRegion = {"selection-overlay-app",
                                   "glic-selection-overlay",
                                   "post-selection-renderer", ".static-region"};

  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kOverlayApp,
                        "el => el.getScreenshotForTesting() !== null"),
      // 0. Verify multi-region selection is enabled.
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.multiRegionSelectionEnabled === true"),

      // 1. Draw first region (drag from 50,50 to 150,150).
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(50, 50)),
      DragMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(150, 150)),
      // Verify first region is active.
      WaitForJsResultAt(
          kOverlayWebContentsId, kRenderer,
          "el => el.hasSelection() && el.selectedRegions.length === 1"),

      // 2. Draw second region (starting far from the first one).
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(300, 300)),
      DragMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(400, 400)),
      // Verify the newly added region which the mouse is on is the active
      // region.
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.hasSelection()"),
      // Verify that the first region is now a static region and that there are
      // 2 total regions.
      WaitForElementVisible(kOverlayWebContentsId, kStaticRegion),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.staticRegions.length === 1 && "
                        "el.selectedRegions.length === 2"),

      // 3. Move mouse back over the first region (center is 100, 100).
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(100, 100)),

      // Verify that hovering upon the first created region is now the active
      // region, and the second region becomes static.
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.hasSelection()"),
      WaitForElementVisible(kOverlayWebContentsId, kStaticRegion),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.staticRegions.length === 1 && "
                        "el.selectedRegions.length === 2")

  );
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest, DeleteActiveRegion) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  const DeepQuery kOverlayApp = {"selection-overlay-app"};
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};
  const DeepQuery kCloseButton = {"selection-overlay-app",
                                  "glic-selection-overlay",
                                  "post-selection-renderer", ".close-button"};
  const DeepQuery kStaticRegion = {"selection-overlay-app",
                                   "glic-selection-overlay",
                                   "post-selection-renderer", ".static-region"};

  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kOverlayApp,
                        "el => el.getScreenshotForTesting() !== null"),
      // 0. Verify multi-region selection is enabled.
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.multiRegionSelectionEnabled === true"),

      // 1. Draw first region (drag from 50,50 to 150,150).
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(50, 50)),
      DragMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(150, 150)),
      // Verify first region is active.
      WaitForJsResultAt(
          kOverlayWebContentsId, kRenderer,
          "el => el.hasSelection() && el.selectedRegions.length === 1"),

      // 2. Draw second region (starting far from the first one).
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(300, 300)),
      DragMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(400, 400)),
      // Verify the newly added region which the mouse is on is the active
      // region.
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.hasSelection()"),
      // Verify that the first region is now a static region and that there are
      // 2 total regions.
      WaitForElementVisible(kOverlayWebContentsId, kStaticRegion),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.staticRegions.length === 1 && "
                        "el.selectedRegions.length === 2"),

      // 3. Move mouse back over the first region (center is 100, 100).
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(100, 100)),

      // Verify that hovering upon the first created region is now the active
      // region, and the second region becomes static.
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.hasSelection()"),
      WaitForElementVisible(kOverlayWebContentsId, kStaticRegion),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.staticRegions.length === 1 && "
                        "el.selectedRegions.length === 2"),
      // Click the close button for closing first region.
      ClickElement(kOverlayWebContentsId, kCloseButton),
      // Now move mouse to the first region.
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(350, 350)),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.hasSelection() && "
                        "el.selectedRegions.length === 1"));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       DeleteLastRegionClosesUI) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kOverlayApp = {"selection-overlay-app"};
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};
  const DeepQuery kCloseButton = {"selection-overlay-app",
                                  "glic-selection-overlay",
                                  "post-selection-renderer", ".close-button"};

  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kOverlayApp,
                        "el => el.getScreenshotForTesting() !== null"),

      // 1. Draw a region (drag from 50,50 to 150,150).
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(50, 50)),
      DragMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(150, 150)),
      // Verify this region is active.
      WaitForJsResultAt(
          kOverlayWebContentsId, kRenderer,
          "el => el.hasSelection() && el.selectedRegions.length === 1"),

      // 2. Move mouse back over the close button.
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(100, 100)),

      // 3. Move mouse directly to the close button.
      MoveMouseTo(kOverlayWebContentsId, kCloseButton),

      // 4. Click the mouse. This avoids failing if the element disappears
      // immediately.
      ClickMouse(),

      // 5. Verify that the overlay is dismissed.
      WaitForHide(OverlayBaseController::kOverlayId));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       OverlayDismissedOnNavigation) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      InstrumentTab(kActiveTab), OpenGlic(),
      ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      // glic-selection-overlay is expected to be displayed.
      WaitForElementVisible(kOverlayWebContentsId, {"selection-overlay-app",
                                                    "glic-selection-overlay"}),
      NavigateWebContents(kActiveTab,
                          embedded_test_server()->GetURL("/empty.html")),
      WaitForHide(OverlayBaseController::kOverlayId));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest, OverlayDismissedOnEsc) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      // glic-selection-overlay is expected to be displayed.
      WaitForElementVisible(kOverlayWebContentsId, {"selection-overlay-app",
                                                    "glic-selection-overlay"}),
      CheckViewProperty(OverlayBaseController::kOverlayId,
                        &views::View::HasFocus, true),
      SendKeyPress(OverlayBaseController::kOverlayId, ui::VKEY_ESCAPE),
      WaitForHide(OverlayBaseController::kOverlayId),
      CheckResult(
          [this]() {
            auto* web_contents =
                browser()->tab_strip_model()->GetActiveWebContents();
            return web_contents && web_contents->GetRenderWidgetHostView() &&
                   web_contents->GetRenderWidgetHostView()->HasFocus();
          },
          true),
      CheckViewProperty(ContentsWebView::kContentsWebViewElementId,
                        &views::View::HasFocus, true));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       EscDismissesOverlayFirst) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      // glic-selection-overlay is expected to be displayed.
      WaitForElementVisible(kOverlayWebContentsId, {"selection-overlay-app",
                                                    "glic-selection-overlay"}),
      FocusElement(kGlicContentsElementId),
      SendKeyPress(kGlicContentsElementId, ui::VKEY_ESCAPE),
      WaitForHide(OverlayBaseController::kOverlayId),
      CheckViewProperty(ContentsWebView::kContentsWebViewElementId,
                        &views::View::HasFocus, false),
      EnsurePresent(kGlicHostElementId),
      SendKeyPress(kGlicContentsElementId, ui::VKEY_ESCAPE),
      WaitForHide(kGlicContentsElementId));
}

// When glic is in floating mode and when only the first tab has context shared,
// on a second tab, pressing esc in the floaty dismisses the floaty and
// therefore the selection overlay in the first tab.
//
// Fails on Wayland platforms and flaky on Mac.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_CHROMEOS)
#define MAYBE_EscDismissesFloatyOnSecondTab \
  DISABLED_EscDismissesFloatyOnSecondTab
#else
#define MAYBE_EscDismissesFloatyOnSecondTab EscDismissesFloatyOnSecondTab
#endif
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       MAYBE_EscDismissesFloatyOnSecondTab) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kAboutBlankTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kEmptyTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  TrackFloatingGlicInstance();
  RunTestSequence(
      InstrumentTab(kAboutBlankTab),
      OpenGlicFloatingWindow(GlicInstrumentMode::kHostAndContents,
                             /*conversation_id=*/std::nullopt),
      ClickMockGlicElement({"#pinFocusedTab"}),
      ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      WaitForElementVisible(kOverlayWebContentsId, {"selection-overlay-app",
                                                    "glic-selection-overlay"}),
      AddInstrumentedTab(kEmptyTab,
                         embedded_test_server()->GetURL("/empty.html")),
      FocusElement(kEmptyTab),
      InAnyContext(ActivateSurface(kGlicHostElementId)),
      InAnyContext(SendKeyPress(kGlicHostElementId, ui::VKEY_ESCAPE)),
      InAnyContext(WaitForHide(kGlicHostElementId)),
      WaitForHide(OverlayBaseController::kOverlayId));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       FocusBackToGlicAfterSelection) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kGlicHasFocus);

  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      WaitForElementVisible(kOverlayWebContentsId, {"selection-overlay-app",
                                                    "glic-selection-overlay"}),
      CheckResult(
          [this]() {
            auto* instance = GetGlicInstanceImpl();
            return instance && instance->HasFocus();
          },
          false),
      PollState(kGlicHasFocus,
                [this]() {
                  auto* instance = GetGlicInstanceImpl();
                  return instance && instance->HasFocus();
                }),
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(10, 10)),
      DragMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(100, 100)),
      WaitForState(kGlicHasFocus, true));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       NoFocusToGlicAfterKeyboardSelection) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      WaitForElementVisible(kOverlayWebContentsId, {"selection-overlay-app",
                                                    "glic-selection-overlay"}),
      CheckResult(
          [this]() {
            auto* instance = GetGlicInstanceImpl();
            return instance && instance->HasFocus();
          },
          false),
      // Trigger the selection from the WebUI mimicking keyboard slider change.
      InAnyContext(WithElement(
          kOverlayWebContentsId,
          [](ui::TrackedElement* el) {
            content::WebContents* overlay_contents =
                InteractiveBrowserTest::AsInstrumentedWebContents(el)
                    ->web_contents();

            static constexpr std::string_view kJs =
                "(async () => {"
                "  const { RegionSource } = await import("
                "      '/lens/selection_overlay_base_handler.js');"
                "  const app = document.querySelector('selection-overlay-app');"
                "  const renderer = app.shadowRoot"
                "      .querySelector('glic-selection-overlay')"
                "      .shadowRoot.querySelector('post-selection-renderer');"
                "  renderer.baseHandler.adjustRegionSelected("
                "      {x: 0.1, y: 0.1, width: 0.2, height: 0.2},"
                "      RegionSource.KEYBOARD);"
                "  return true;"
                "})();";

            ASSERT_TRUE(content::ExecJs(overlay_contents, kJs));
          })),
      // Wait deterministically for the selection to be processed and rendered.
      WaitForJsResultAt(kOverlayWebContentsId,
                        {"selection-overlay-app", "glic-selection-overlay",
                         "post-selection-renderer"},
                        "el => el.selectedRegions.length === 1"),
      // Verify that glic still does not have focus.
      CheckResult(
          [this]() {
            auto* instance = GetGlicInstanceImpl();
            return instance && instance->HasFocus();
          },
          false));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       BubbleHidesAfterSelection) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      WaitForShow(kLensPreselectionBubbleElementId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(50, 50)),
      DragMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(150, 150)),
      WaitForHide(kLensPreselectionBubbleElementId));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       BubbleReshowOnTabSwitches) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      Do([this]() { chrome::AddTabAt(browser(), GetEmptyDocURL(), -1, true); }),
      Do([this]() { browser()->tab_strip_model()->ActivateTabAt(0); }),
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      WaitForShow(kLensPreselectionBubbleElementId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      // 1. Switch to Tab B (index 1) and verify bubble is hidden
      Do([this]() { browser()->tab_strip_model()->ActivateTabAt(1); }),
      WaitForHide(kLensPreselectionBubbleElementId),
      // 2. Switch back to Tab A (index 0) and verify bubble is reshown
      Do([this]() { browser()->tab_strip_model()->ActivateTabAt(0); }),
      WaitForShow(kLensPreselectionBubbleElementId));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       BubbleHiddenOnTabSwitchesAfterSelection) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kHasSelection);

  RunTestSequence(
      Do([this]() { chrome::AddTabAt(browser(), GetEmptyDocURL(), -1, true); }),
      Do([this]() { browser()->tab_strip_model()->ActivateTabAt(0); }),
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      WaitForShow(kLensPreselectionBubbleElementId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      // `WaitForHide(kLensPreselectionBubbleElementId)` will satisfy as soon as
      // the mouse click is registered. Makes sure the browser receives the
      // selected region before switching tabs. Otherwise the test is flaky on
      // slow bots such as MSAN / ASAN.
      PollState(kHasSelection,
                [this]() {
                  return SelectionOverlayController::FromTabWebContents(
                             browser()->tab_strip_model()->GetWebContentsAt(0))
                             ->GetSelectedRegionCount() == 1;
                }),
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(50, 50)),
      DragMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(150, 150)),
      WaitForHide(kLensPreselectionBubbleElementId),
      WaitForState(kHasSelection, true),
      Do([this]() { browser()->tab_strip_model()->ActivateTabAt(1); }),
      Do([this]() { browser()->tab_strip_model()->ActivateTabAt(0); }),
      EnsureNotPresent(kLensPreselectionBubbleElementId));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest, BubbleUIColor) {
  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      WaitForShow(kLensPreselectionBubbleElementId),
      WaitForShow(lens::LensPreselectionBubble::kCancelButtonElementId),
      CheckView(kLensPreselectionBubbleElementId,
                [](views::View* view) {
                  auto* bubble =
                      static_cast<views::BubbleDialogDelegateView*>(view);
                  return bubble->background_color() ==
                         kColorGlicSelectionOverlayToast;
                }),
      CheckView(lens::LensPreselectionBubble::kCancelButtonElementId,
                [](views::View* view) {
                  auto* button = static_cast<views::MdTextButton*>(view);
                  return button->GetBgColorOverride() ==
                         kColorGlicSelectionOverlayToast;
                }),
      CheckView(lens::LensPreselectionBubble::kCancelButtonElementId,
                [](views::View* view) {
                  auto* button = static_cast<views::MdTextButton*>(view);
                  return button->GetCurrentTextColor() ==
                         button->GetColorProvider()->GetColor(
                             kColorGlicSelectionOverlayToastCancelButton);
                }));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest, BubbleUICancelClicked) {
  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      WaitForShow(kLensPreselectionBubbleElementId),
      WaitForShow(lens::LensPreselectionBubble::kCancelButtonElementId),
      PressButton(lens::LensPreselectionBubble::kCancelButtonElementId),
      WaitForHide(OverlayBaseController::kOverlayId));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest, BubbleUIIcon) {
  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      WaitForShow(kLensPreselectionBubbleElementId),
      CheckView(kLensPreselectionBubbleElementId, [](views::View* view) {
        auto* bubble = static_cast<views::BubbleDialogDelegateView*>(view);
        for (views::View* child : bubble->children()) {
          auto* image_view = views::AsViewClass<views::ImageView>(child);
          if (image_view) {
            const ui::ImageModel& model = image_view->GetImageModel();
            if (model.IsVectorIcon()) {
              return model.GetVectorIcon().vector_icon() ==
                     &(features::IsRoundedIconsEnabled()
                           ? vector_icons::kCropFreeIcon
                           : vector_icons::kCropFreeOldIcon);
            }
          }
        }
        return false;
      }));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       SelectionDisabledWithTaskActingOnTab) {
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(
      ui::test::PollingStateObserver<
          std::optional<actor::mojom::ActionResultCode>>,
      kAddTabResult);
  std::optional<actor::mojom::ActionResultCode> add_tab_result;

  RunTestSequence(
      OpenGlic(),
      // Start a task on the current tab.
      Do([this, &add_tab_result]() {
        auto* actor_service =
            actor::ActorKeyedService::Get(browser()->GetProfile());
        ASSERT_TRUE(actor_service);
        actor::TaskId task_id = actor_service->CreateTask(
            actor::TestTaskSourceInfo(), actor::NoEnterprisePolicyChecker());
        actor::ActorTask* task = actor_service->GetTask(task_id);
        ASSERT_TRUE(task);
        content::WebContents* web_contents =
            browser()->tab_strip_model()->GetActiveWebContents();
        tabs::TabInterface* tab =
            tabs::TabInterface::GetFromContents(web_contents);
        ASSERT_TRUE(tab);
        task->AddTab(
            tab->GetHandle(), /*stop_task_on_detach=*/true,
            base::BindLambdaForTesting(
                [&add_tab_result](actor::mojom::ActionResultPtr result) {
                  add_tab_result = result->code;
                }));
      }),
      PollState(kAddTabResult, [&add_tab_result]() { return add_tab_result; }),
      WaitForState(kAddTabResult,
                   std::make_optional(actor::mojom::ActionResultCode::kOk)),
      ClickMockGlicElement({"#captureRegionBtn"}), Wait(base::Seconds(1)),
      EnsureNotPresent(OverlayBaseController::kOverlayId));
}

class SelectionOverlayHotkeyInteractiveTest
    : public SelectionOverlayInteractiveTest {
 public:
  SelectionOverlayHotkeyInteractiveTest() {
    scoped_feature_list_.InitWithFeatures(
        {::features::kGlicDefaultTabContextSetting}, {});
  }
  ~SelectionOverlayHotkeyInteractiveTest() override = default;

  void SetUpOnMainThread() override {
    SelectionOverlayInteractiveTest::SetUpOnMainThread();
    g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                                 true);
  }

  void TearDownOnMainThread() override {
    g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                                 false);
    SelectionOverlayInteractiveTest::TearDownOnMainThread();
  }

  // Only call this on the browser UI thread.
  static bool IsHotkeySupported() {
    // ChromeOS uses ash's accelerator controller rather than global accelerator
    // listener.
#if BUILDFLAG(IS_CHROMEOS)
    if (ash::Shell::HasInstance()) {
      return ash::Shell::Get()->accelerator_controller() != nullptr;
    }
    return false;
#else
    auto* const global_shortcut_listener =
        ui::GlobalAcceleratorListener::GetInstance();
    return global_shortcut_listener != nullptr &&
           !global_shortcut_listener->IsRegistrationHandledExternally();
#endif
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Flaky on linux.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_HotkeyTogglesSelectionOverlayOnOff \
  DISABLED_HotkeyTogglesSelectionOverlayOnOff
#else
#define MAYBE_HotkeyTogglesSelectionOverlayOnOff \
  HotkeyTogglesSelectionOverlayOnOff
#endif
IN_PROC_BROWSER_TEST_F(SelectionOverlayHotkeyInteractiveTest,
                       MAYBE_HotkeyTogglesSelectionOverlayOnOff) {
  if (!IsHotkeySupported()) {
    GTEST_SKIP() << "Hotkey not supported on the platform";
  }

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      OpenGlic(),
      // SimulateAcceleratorPress() did not work.
      Do([this]() {
        content::WebContents* web_contents =
            browser()->tab_strip_model()->GetActiveWebContents();
        tabs::TabInterface* tab =
            tabs::TabInterface::GetFromContents(web_contents);
        GlicKeyedService* glic_keyed_service =
            GlicKeyedService::Get(browser()->GetProfile());
        GlicInvokeOptions options(
            glic::mojom::InvocationSource::kCaptureRegionHotkey);
        options.wait_for_panel_open = true;
        options.target = Target(*tab);
        glic_keyed_service->Invoke(std::move(options));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      WaitForElementVisible(kOverlayWebContentsId, {"selection-overlay-app",
                                                    "glic-selection-overlay"}),
      Do([this]() {
        content::WebContents* web_contents =
            browser()->tab_strip_model()->GetActiveWebContents();
        SelectionOverlayController::FromTabWebContents(web_contents)->Close();
      }),
      WaitForHide(OverlayBaseController::kOverlayId));
}

IN_PROC_BROWSER_TEST_F(
    SelectionOverlayHotkeyInteractiveTest,
    CannotRequestCaptureRegionViaHotkeyWithoutTabContextPermission) {
  if (!IsHotkeySupported()) {
    GTEST_SKIP() << "Hotkey not supported on the platform";
  }
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);

  RunTestSequence(
      InstrumentTab(kActiveTab),
      // chrome://settings/'s context cannot be shared.
      NavigateWebContents(kActiveTab, GURL(chrome::kChromeUISettingsURL)),
      OpenGlic(),
      // SimulateAcceleratorPress() did not work.
      Do([this]() {
        content::WebContents* web_contents =
            browser()->tab_strip_model()->GetActiveWebContents();
        tabs::TabInterface* tab =
            tabs::TabInterface::GetFromContents(web_contents);
        GlicKeyedService* glic_keyed_service =
            GlicKeyedService::Get(browser()->GetProfile());
        GlicInvokeOptions options(
            glic::mojom::InvocationSource::kCaptureRegionHotkey);
        options.wait_for_panel_open = true;
        options.target = Target(*tab);
        glic_keyed_service->Invoke(std::move(options));
      }),
      Wait(base::Seconds(1)),
      EnsureNotPresent(OverlayBaseController::kOverlayId));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithPolyline,
                       SelectionPolylineWebUI) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};

  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),

      // Trigger the polyline selection from the WebUI.
      InAnyContext(WithElement(
          kOverlayWebContentsId,
          [](ui::TrackedElement* el) {
            content::WebContents* overlay_contents =
                InteractiveBrowserTest::AsInstrumentedWebContents(el)
                    ->web_contents();

            static constexpr std::string_view kJs =
                "(async () => {"
                "  const { RegionSource } = await import("
                "      '/lens/selection_overlay_base_handler.js');"
                "  const app = document.querySelector('selection-overlay-app');"
                "  const renderer = app.shadowRoot"
                "      .querySelector('glic-selection-overlay')"
                "      .shadowRoot.querySelector('post-selection-renderer');"
                "  renderer.baseHandler.adjustPolylineSelected("
                "      [{x: 0.1, y: 0.1}, {x: 0.2, y: 0.2}, {x: 0.3, y: 0.1}],"
                "      RegionSource.SELECTION);"
                "  return true;"
                "})();";

            ASSERT_TRUE(content::ExecJs(overlay_contents, kJs));
          })),

      // Verify that the region contains the polyline points.
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        R"(el => {
                          const p = el.selectedRegions[0].polyline;
                          return el.selectedRegions.length === 1 &&
                                 p.length === 3 &&
                                 Math.abs(p[0].x - 0.1) < 0.001 &&
                                 Math.abs(p[0].y - 0.1) < 0.001 &&
                                 Math.abs(p[1].x - 0.2) < 0.001 &&
                                 Math.abs(p[1].y - 0.2) < 0.001 &&
                                 Math.abs(p[2].x - 0.3) < 0.001 &&
                                 Math.abs(p[2].y - 0.1) < 0.001;
                        })"));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithTouchPolyline,
                       TouchDragSelectsPolylineAndMouseDragSelectsRect) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  const DeepQuery kOverlay = {"selection-overlay-app",
                              "glic-selection-overlay"};
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};

  RunTestSequence(OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
                  WaitForShow(OverlayBaseController::kOverlayId),
                  InstrumentNonTabWebView(kOverlayWebContentsId,
                                          OverlayBaseController::kOverlayId),
                  WaitForJsResultAt(kOverlayWebContentsId, kOverlay,
                                    "el => el.isScreenshotRendered && "
                                    "el.getBoundingRect().width > 0 && "
                                    "el.getBoundingRect().height > 0"),

                  // Simulate a touch drag in the overlay WebUI, followed by a
                  // real mouse drag.
                  CheckJsResultAt(kOverlayWebContentsId, kOverlay, R"(
        async overlay => {
          const rect = overlay.getBoundingRect();
          const toClient = (x, y) => ({
            x: rect.left + x * rect.width,
            y: rect.top + y * rect.height,
          });
          const nextFrame = () =>
              new Promise(r => requestAnimationFrame(() => r()));
          const dispatch = (type, pt) => {
            overlay.dispatchEvent(new PointerEvent(type, {
              pointerId: 1,
              pointerType: 'touch',
              bubbles: true,
              composed: true,
              button: 0,
              clientX: pt.x,
              clientY: pt.y,
              isPrimary: true,
            }));
          };
          const points = [
            {x: 0.1, y: 0.1},
            {x: 0.2, y: 0.2},
            {x: 0.3, y: 0.25},
            {x: 0.35, y: 0.15},
          ];
          dispatch('pointerdown', toClient(points[0].x, points[0].y));
          for (let i = 1; i < points.length; i++) {
            dispatch('pointermove', toClient(points[i].x, points[i].y));
            await nextFrame();
          }
          const last = points[points.length - 1];
          dispatch('pointerup', toClient(last.x, last.y));
          return true;
        }
      )"),
                  WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                                    "el => el.selectedRegions.length === 1"),
                  MoveMouseTo(OverlayBaseController::kOverlayId,
                              GetPointWithOffset(300, 300)),
                  DragMouseTo(OverlayBaseController::kOverlayId,
                              GetPointWithOffset(400, 400)),

                  // Verify the browser accepted and echoed back one polyline
                  // region and one rectangular region.
                  WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                                    R"(el => {
                          if (el.selectedRegions.length !== 2) {
                            return false;
                          }
                          const polylines = el.selectedRegions.filter(
                              r => r.polyline && r.polyline.length > 2);
                          const rects = el.selectedRegions.filter(
                              r => !r.polyline || r.polyline.length === 0);
                          return polylines.length === 1 && rects.length === 1;
                        })"));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithSplitView,
                       OverlayRemainsOnFocusChangeInSplitView) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      Do([this]() { chrome::AddTabAt(browser(), GetEmptyDocURL(), -1, true); }),
      EnterSplitView(/*active_tab=*/0, /*other_tab=*/1), Do([this]() {
        browser()->tab_strip_model()->ActivateTabAt(0);
        TrackGlicInstanceWithTabIndex(0);
      }),
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      CheckResult(GetOverlayVisibilityAt(0), true),
      ObserveState(kActiveTabChanged, browser()->tab_strip_model()),
      FocusInactiveTabInSplit(), WaitForState(kActiveTabChanged, true),
      CheckResult(GetOverlayVisibilityAt(0), true));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithSplitView,
                       OverlayFocusActivatesItsTabInSplitView) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<int>,
                                      kActiveTabIndex);

  RunTestSequence(
      Do([this]() { chrome::AddTabAt(browser(), GetEmptyDocURL(), -1, true); }),
      EnterSplitView(/*active_tab=*/0, /*other_tab=*/1), Do([this]() {
        browser()->tab_strip_model()->ActivateTabAt(0);
        TrackGlicInstanceWithTabIndex(0);
      }),
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      PollState(
          kActiveTabIndex,
          [this]() { return browser()->tab_strip_model()->active_index(); }),
      FocusInactiveTabInSplit(), WaitForState(kActiveTabIndex, 1),
      // The overlay covers tab 0, so focusing it must bring tab 0 back.
      MoveMouseTo(base::BindLambdaForTesting([this]() {
        return GetOverlayView(browser(), 0)->GetBoundsInScreen().CenterPoint();
      })),
      ClickMouse(), WaitForState(kActiveTabIndex, 0),
      CheckResult(GetOverlayVisibilityAt(0), true));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithSplitView,
                       OverlaySticksToTabOnReverse) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      Do([this]() { chrome::AddTabAt(browser(), GetEmptyDocURL(), -1, true); }),
      EnterSplitView(/*active_tab=*/0, /*other_tab=*/1), Do([this]() {
        browser()->tab_strip_model()->ActivateTabAt(0);
        TrackGlicInstanceWithTabIndex(0);
      }),
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      CheckResult(GetOverlayVisibilityAt(0), true),
      ObserveState(kActiveTabChanged, browser()->tab_strip_model()),
      PressButton(kToolbarSplitTabsToolbarButtonElementId),
      WaitForShow(SplitTabMenuModel::kReversePositionMenuItem),
      SelectMenuItem(SplitTabMenuModel::kReversePositionMenuItem),
      WaitForState(kActiveTabChanged, true),
      CheckResult(GetOverlayVisibilityAt(1), true),
      CheckResult(GetOverlayVisibilityAt(0), false));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithSplitView,
                       OverlaySticksToTabOnSplitAndConfined) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      CheckResult(GetOverlayVisibilityAt(0), true), Do([this]() {
        chrome::AddTabAt(browser(), GetEmptyDocURL(), -1, false);
      }),
      EnterSplitView(/*active_tab=*/0, /*other_tab=*/1),
      CheckResult(GetOverlayVisibilityAt(0), true),
      CheckOverlayBoundsMatchContents(0),
      CheckOverlayRoundedCorners(
          0, MultiContentsView::kSplitViewContentRoundedCorners));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithSplitView,
                       OverlayRespectsSplitViewRoundedCorners) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      Do([this]() { chrome::AddTabAt(browser(), GetEmptyDocURL(), -1, true); }),
      EnterSplitView(/*active_tab=*/0, /*other_tab=*/1), Do([this]() {
        browser()->tab_strip_model()->ActivateTabAt(0);
        TrackGlicInstanceWithTabIndex(0);
      }),
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      CheckResult(GetOverlayVisibilityAt(0), true),
      CheckOverlayRoundedCorners(
          0, MultiContentsView::kSplitViewContentRoundedCorners));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithSplitView,
                       OverlayHiddenOnSwapOutAndReshowsOnFocus) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      Do([this]() {
        chrome::AddTabAt(browser(), GetEmptyDocURL(), -1, true);
        chrome::AddTabAt(browser(), GetEmptyDocURL(), -1, true);
      }),
      // SplitView(tab0|tab1), tab2. Tab0 is the focus.
      EnterSplitView(/*active_tab=*/0, /*other_tab=*/1), Do([this]() {
        browser()->tab_strip_model()->ActivateTabAt(0);
        TrackGlicInstanceWithTabIndex(0);
      }),
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      CheckResult(GetOverlayVisibilityAt(0), true),
      ObserveState(kActiveTabChanged, browser()->tab_strip_model()),
      // SplitView(tab2|tab1), tab0. Tab2 is the focus.
      Do([this]() {
        auto* tab_0 = browser()->tab_strip_model()->GetTabAtIndex(0);
        browser()->tab_strip_model()->UpdateTabInSplit(
            tab_0->GetHandle(),
            browser()->tab_strip_model()->GetTabAtIndex(2)->GetHandle(),
            TabStripModel::SplitUpdateType::kSwap);
      }),
      WaitForState(kActiveTabChanged, true),
      CheckResult(GetOverlayVisibilityAt(2), false),
      Do([this]() { browser()->tab_strip_model()->ActivateTabAt(2); }),
      CheckResult(GetOverlayVisibilityAt(2), true),
      CheckOverlayBoundsMatchContents(2));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithSplitView,
                       OverlaySticksToTabAOnSwapSibling) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      Do([this]() {
        chrome::AddTabAt(browser(), GetEmptyDocURL(), -1, true);
        chrome::AddTabAt(browser(), GetEmptyDocURL(), -1, true);
      }),
      // SplitView(tab0|tab1), tab2. Tab0 is the focus.
      EnterSplitView(/*active_tab=*/0, /*other_tab=*/1), Do([this]() {
        browser()->tab_strip_model()->ActivateTabAt(0);
        TrackGlicInstanceWithTabIndex(0);
      }),
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      CheckResult(GetOverlayVisibilityAt(0), true),
      // SplitView(tab0|tab2), tab1. Tab0 is the focus.
      Do([this]() {
        auto* tab_1 = browser()->tab_strip_model()->GetTabAtIndex(1);
        browser()->tab_strip_model()->UpdateTabInSplit(
            tab_1->GetHandle(),
            browser()->tab_strip_model()->GetTabAtIndex(2)->GetHandle(),
            TabStripModel::SplitUpdateType::kSwap);
      }),
      CheckResult(GetOverlayVisibilityAt(0), true),
      CheckOverlayBoundsMatchContents(0));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithSplitView,
                       OverlayGoneWhenTabClosed) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      Do([this]() { chrome::AddTabAt(browser(), GetEmptyDocURL(), -1, true); }),
      EnterSplitView(/*active_tab=*/0, /*other_tab=*/1), Do([this]() {
        browser()->tab_strip_model()->ActivateTabAt(0);
        TrackGlicInstanceWithTabIndex(0);
      }),
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      CheckResult(GetOverlayVisibilityAt(0), true),
      // Close tab 0 (in focus) and wait for focus change.
      ObserveState(kActiveTabChanged, browser()->tab_strip_model()),
      PressButton(kToolbarSplitTabsToolbarButtonElementId),
      WaitForShow(SplitTabMenuModel::kCloseStartTabMenuItem),
      SelectMenuItem(SplitTabMenuModel::kCloseStartTabMenuItem),
      WaitForState(kActiveTabChanged, true),
      CheckResult(GetOverlayVisibilityAt(0), false));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithSplitView,
                       OverlayRemainsAndExpandsWhenSiblingClosed) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      Do([this]() { chrome::AddTabAt(browser(), GetEmptyDocURL(), -1, true); }),
      EnterSplitView(/*active_tab=*/0, /*other_tab=*/1), Do([this]() {
        browser()->tab_strip_model()->ActivateTabAt(0);
        TrackGlicInstanceWithTabIndex(0);
      }),
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      CheckResult(GetOverlayVisibilityAt(0), true),
      // Close tab 1 (not in focus).
      PressButton(kToolbarSplitTabsToolbarButtonElementId),
      WaitForShow(SplitTabMenuModel::kCloseEndTabMenuItem),
      SelectMenuItem(SplitTabMenuModel::kCloseEndTabMenuItem),
      WaitForHide(SplitTabMenuModel::kCloseEndTabMenuItem),
      CheckOverlayBoundsMatchContents(0));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       CloseFloatingWindowClearsOverlay) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  TrackFloatingGlicInstance();
  RunTestSequence(
      SetOnIncompatibleAction(OnIncompatibleAction::kSkipTest,
                              "Wayland unsupported"),
      OpenGlicFloatingWindow(GlicInstrumentMode::kHostAndContents,
                             /*conversation_id=*/std::nullopt),
      ClickMockGlicElement({"#pinFocusedTab"}),
      ActivateSurface(kBrowserViewElementId),
      WaitForJsResultAt(kGlicContentsElementId, {"body"},
                        "el => window.client.getFocusedTabId() !== ''"),
      ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      WaitForElementVisible(kOverlayWebContentsId, {"selection-overlay-app",
                                                    "glic-selection-overlay"}),
      ActivateSurface(kBrowserViewElementId), CloseGlicWindow(),
      WaitForHide(OverlayBaseController::kOverlayId));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       CloseSidePanelClearsOverlay) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => el.getScreenshotForTesting() !== null"),
      WaitForElementVisible(kOverlayWebContentsId, {"selection-overlay-app",
                                                    "glic-selection-overlay"}),
      ToggleGlicWindow(GlicWindowMode::kAttached),
      InAnyContext(WaitForHide(kGlicHostElementId)),
      WaitForHide(OverlayBaseController::kOverlayId));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTest,
                       PromptHiddenByDefaultWhenDisabled) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kOverlayApp = {"selection-overlay-app"};
  const DeepQuery kSelectionOverlay = {"selection-overlay-app",
                                       "glic-selection-overlay"};

  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kOverlayApp,
                        "el => el.getScreenshotForTesting() !== null"),
      WaitForElementVisible(kOverlayWebContentsId, kSelectionOverlay),
      WaitForJsResultAt(
          kOverlayWebContentsId, kSelectionOverlay,
          "el => el.isScreenshotRendered && el.selectionOverlayRect.width > 0 "
          "&& el.selectionOverlayRect.height > 0"),
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(50, 50)),
      DragMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(150, 150)),
      // Wait for the region so the check below runs after the drag.
      WaitForJsResultAt(kOverlayWebContentsId,
                        {"selection-overlay-app", "glic-selection-overlay",
                         "post-selection-renderer"},
                        "el => el.selectedRegions.length === 1"),
      CheckJsResultAt(
          kOverlayWebContentsId, kSelectionOverlay,
          "el => el.shadowRoot.querySelector('#floatingPromptContainer') === "
          "null"));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithPrompt,
                       ClickActionChipTriggersExecution) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kOverlayApp = {"selection-overlay-app"};
  const DeepQuery kSelectionOverlay = {"selection-overlay-app",
                                       "glic-selection-overlay"};

  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kOverlayApp,
                        "el => el.getScreenshotForTesting() !== null"),
      WaitForElementVisible(kOverlayWebContentsId, kSelectionOverlay),
      WaitForJsResultAt(
          kOverlayWebContentsId, kSelectionOverlay,
          "el => el.isScreenshotRendered && el.selectionOverlayRect.width > 0 "
          "&& el.selectionOverlayRect.height > 0"),
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(50, 50)),
      DragMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(150, 150)),
      WaitForJsResultAt(
          kOverlayWebContentsId, kSelectionOverlay,
          "el => {"
          "  const chips = "
          "Array.from(el.shadowRoot.querySelectorAll('.action-chip'));"
          "  const chip = chips.find(c => "
          "c.querySelector('.chip-label')?.textContent === 'Ask Gemini');"
          "  if (!chip) return false;"
          "  chip.click();"
          "  return true;"
          "}"));
}

// The "Ask about this" toolbar action opens the overlay and attributes the
// session to the toolbar entry point.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithPrompt,
                       ToolbarActionShowsOverlay) {
  const auto GetToolbarAction = [this]() {
    return actions::ActionManager::Get().FindAction(
        kActionGlicSmartSelectionToolbar,
        BrowserActions::From(browser())->root_action_item());
  };
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  base::HistogramTester histogram_tester;

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab),
      // Fail fast instead of timing out in WaitForShow() below.
      CheckResult(
          [GetToolbarAction]() { return GetToolbarAction() != nullptr; }, true),
      Do([GetToolbarAction]() { GetToolbarAction()->InvokeAction(); }),
      WaitForShow(OverlayBaseController::kOverlayId), Do([&histogram_tester]() {
        histogram_tester.ExpectUniqueSample(
            "SmartSelection.Invocation.ByEntryPoint",
            ::selection::EntryPoint::kToolbarButton, 1);
      }));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithPrompt,
                       SubmitPromptInputOnEnter) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kOverlayApp = {"selection-overlay-app"};
  const DeepQuery kSelectionOverlay = {"selection-overlay-app",
                                       "glic-selection-overlay"};

  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kOverlayApp,
                        "el => el.getScreenshotForTesting() !== null"),
      WaitForElementVisible(kOverlayWebContentsId, kSelectionOverlay),
      WaitForJsResultAt(
          kOverlayWebContentsId, kSelectionOverlay,
          "el => el.isScreenshotRendered && el.selectionOverlayRect.width > 0 "
          "&& el.selectionOverlayRect.height > 0"),
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(50, 50)),
      DragMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(150, 150)),
      WaitForJsResultAt(kOverlayWebContentsId,
                        {"selection-overlay-app", "glic-selection-overlay",
                         "post-selection-renderer"},
                        "el => el.selectedRegions.length === 1"),
      WaitForJsResultAt(
          kOverlayWebContentsId, kSelectionOverlay,
          "el => el.shadowRoot.querySelector('#promptInput') !== null"),
      WaitForJsResultAt(kOverlayWebContentsId, kSelectionOverlay,
                        "el => document.hasFocus() && "
                        "el.shadowRoot.activeElement === "
                        "el.shadowRoot.querySelector('#promptInput')"),
      CheckResult(
          [this]() {
            auto* instance = GetGlicInstanceImpl();
            return instance && instance->HasFocus();
          },
          false),
      WaitForPageContext(kOverlayWebContentsId),
      ExecuteJsAt(
          kOverlayWebContentsId, kSelectionOverlay,
          "el => {"
          "  const input = el.shadowRoot.querySelector('#promptInput');"
          "  input.value = 'Explain this image';"
          "  input.dispatchEvent(new KeyboardEvent('keydown', {key: 'Enter', "
          "bubbles: true}));"
          "}"));
}

namespace {

class SelectionOverlayInteractiveTestWithGoogleSearch
    : public SelectionOverlayInteractiveTestWithPrompt {
 public:
  SelectionOverlayInteractiveTestWithGoogleSearch() {
    feature_list_.InitAndEnableFeature(lens::kSmartSelectionGoogleSearch);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithGoogleSearch,
                       TabKeyCyclesEndpointsAndRetainsFocusInInput) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(
      ui::test::PollingStateObserver<
          std::optional<::selection::mojom::PromptEndpointId>>,
      kActiveEndpointId);
  const DeepQuery kSelectionOverlay = {"selection-overlay-app",
                                       "glic-selection-overlay"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kSelectionOverlay,
                        "el => document.hasFocus() && "
                        "el.shadowRoot.activeElement === "
                        "el.shadowRoot.querySelector('#promptInput') && "
                        "el.promptEndpoints.length === 2"),
      CheckResult(
          [this]() {
            return GetController()->GetActivePromptEndpointIdForTesting();
          },
          ::selection::mojom::PromptEndpointId::kGemini),
      ExecuteJsAt(kOverlayWebContentsId, kSelectionOverlay,
                  "el => { "
                  "el.shadowRoot.querySelector('#promptInput').value = "
                  "'test prompt'; }"),
      PollState(
          kActiveEndpointId,
          [this]() -> std::optional<::selection::mojom::PromptEndpointId> {
            return GetController()
                       ? GetController()->GetActivePromptEndpointIdForTesting()
                       : std::nullopt;
          }),
      SendKeyPress(kOverlayWebContentsId, ui::VKEY_TAB),
      WaitForJsResultAt(kOverlayWebContentsId, kSelectionOverlay,
                        "el => document.hasFocus() && "
                        "el.activeEndpointIndex === 1 && "
                        "el.shadowRoot.activeElement === "
                        "el.shadowRoot.querySelector('#promptInput') && "
                        "el.shadowRoot.querySelector('#promptInput').value "
                        "=== 'test prompt'"),
      WaitForState(kActiveEndpointId,
                   std::make_optional(
                       ::selection::mojom::PromptEndpointId::kGoogleSearch)),
      SendKeyPress(kOverlayWebContentsId, ui::VKEY_TAB, ui::EF_SHIFT_DOWN),
      WaitForJsResultAt(kOverlayWebContentsId, kSelectionOverlay,
                        "el => document.hasFocus() && "
                        "el.activeEndpointIndex === 0 && "
                        "el.shadowRoot.activeElement === "
                        "el.shadowRoot.querySelector('#promptInput') && "
                        "el.shadowRoot.querySelector('#promptInput').value "
                        "=== 'test prompt'"),
      WaitForState(
          kActiveEndpointId,
          std::make_optional(::selection::mojom::PromptEndpointId::kGemini)));
}

IN_PROC_BROWSER_TEST_F(
    SelectionOverlayInteractiveTestWithGoogleSearch,
    ClickEndpointSwitcherButtonSwitchesEndpointsAndRetainsFocusInInput) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(
      ui::test::PollingStateObserver<
          std::optional<::selection::mojom::PromptEndpointId>>,
      kActiveEndpointId);
  const DeepQuery kSelectionOverlay = {"selection-overlay-app",
                                       "glic-selection-overlay"};
  const DeepQuery kEndpointIcon = {"selection-overlay-app",
                                   "glic-selection-overlay", "#endpointIcon"};
  const DeepQuery kEndpointSwitcherButton = {"selection-overlay-app",
                                             "glic-selection-overlay",
                                             ".endpoint-switcher-button"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kSelectionOverlay,
                        "el => document.hasFocus() && "
                        "el.shadowRoot.activeElement === "
                        "el.shadowRoot.querySelector('#promptInput') && "
                        "el.promptEndpoints.length === 2"),
      WaitForElementVisible(kOverlayWebContentsId, kEndpointSwitcherButton),
      ExecuteJsAt(kOverlayWebContentsId, kSelectionOverlay,
                  "el => { "
                  "el.shadowRoot.querySelector('#promptInput').value = "
                  "'test prompt'; }"),
      // Clicking the icon inside the pill focuses the input without switching.
      ClickElement(kOverlayWebContentsId, kEndpointIcon),
      CheckJsResultAt(kOverlayWebContentsId, kSelectionOverlay,
                      "el => el.activeEndpointIndex === 0 && "
                      "el.shadowRoot.activeElement === "
                      "el.shadowRoot.querySelector('#promptInput') && "
                      "el.shadowRoot.querySelector('#promptInput').value === "
                      "'test prompt'",
                      true),
      PollState(
          kActiveEndpointId,
          [this]() -> std::optional<::selection::mojom::PromptEndpointId> {
            return GetController()
                       ? GetController()->GetActivePromptEndpointIdForTesting()
                       : std::nullopt;
          }),
      // Clicking the circle button switches to Google Search and retains focus.
      ClickElement(kOverlayWebContentsId, kEndpointSwitcherButton),
      WaitForJsResultAt(kOverlayWebContentsId, kSelectionOverlay,
                        "el => document.hasFocus() && "
                        "el.activeEndpointIndex === 1 && "
                        "el.shadowRoot.activeElement === "
                        "el.shadowRoot.querySelector('#promptInput') && "
                        "el.shadowRoot.querySelector('#promptInput').value "
                        "=== 'test prompt'"),
      WaitForState(kActiveEndpointId,
                   std::make_optional(
                       ::selection::mojom::PromptEndpointId::kGoogleSearch)),
      // Wait for any slide-in switch animation to finish and clean up before
      // clicking the button back to Gemini.
      WaitForJsResultAt(
          kOverlayWebContentsId, kSelectionOverlay,
          "el => !el.shadowRoot.querySelector('.searchbox-pill-ghost') && "
          "!el.shadowRoot.querySelector('.searchbox-pill-spacer') && "
          "el.shadowRoot.getAnimations().length === 0"),
      ClickElement(kOverlayWebContentsId, kEndpointSwitcherButton),
      WaitForJsResultAt(kOverlayWebContentsId, kSelectionOverlay,
                        "el => document.hasFocus() && "
                        "el.activeEndpointIndex === 0 && "
                        "el.shadowRoot.activeElement === "
                        "el.shadowRoot.querySelector('#promptInput') && "
                        "el.shadowRoot.querySelector('#promptInput').value "
                        "=== 'test prompt'"),
      WaitForState(
          kActiveEndpointId,
          std::make_optional(::selection::mojom::PromptEndpointId::kGemini)));
}

// A session the side panel started stays up after a prompt is submitted: the
// panel owns it. (A session started from the page closes instead; see
// SubmitPromptWithSelectedRegion in selection_overlay_browsertest.cc.)
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithPrompt,
                       SubmitPromptKeepsPanelSession) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kSelectionOverlay = {"selection-overlay-app",
                                       "glic-selection-overlay"};

  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(
          kOverlayWebContentsId, kSelectionOverlay,
          "el => el.isScreenshotRendered && el.selectionOverlayRect.width > 0 "
          "&& el.selectionOverlayRect.height > 0"),
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(50, 50)),
      DragMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(150, 150)),
      WaitForJsResultAt(
          kOverlayWebContentsId, kSelectionOverlay,
          "el => el.shadowRoot.querySelector('#promptInput') !== null"),
      WaitForPageContext(kOverlayWebContentsId), Do([this]() {
        static_cast<selection::SelectionOverlayPageHandler*>(GetController())
            ->SubmitPrompt("Explain this region");
      }),
      // The prompt reaches the web client, and the overlay is still up with
      // its region.
      WaitForJsResultAt(kGlicContentsElementId, {"#invocationLog"},
                        "el => el.textContent.includes('Explain this region')"),
      CheckResult([this]() { return GetController()->state(); },
                  OverlayBaseController::State::kOverlay),
      CheckResult(
          [this]() { return GetController()->GetSelectedRegionCount(); }, 1u));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithPrompt,
                       PromptInputFocusedOnShowWithSelection) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kSelectionOverlay = {"selection-overlay-app",
                                       "glic-selection-overlay"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kSelectionOverlay,
                        "el => document.hasFocus() && "
                        "el.shadowRoot.activeElement === "
                        "el.shadowRoot.querySelector('#promptInput')"));
}

// With the prompt box enabled, clicking or dragging on the scrim does not
// dismiss the overlay; the close button still dismisses it.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithPrompt,
                       ScrimClickAndDragDoNotDismissOverlay) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kOverlay = {"selection-overlay-app",
                              "glic-selection-overlay"};
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};
  const DeepQuery kCloseButton = {"selection-overlay-app",
                                  "glic-selection-overlay",
                                  "post-selection-renderer", ".close-button"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithSelection(selection::InteractionOptions::New(
            /*hide_handles=*/false, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(
          kOverlayWebContentsId, kOverlay,
          "el => el.isScreenshotRendered && el.selectionOverlayRect.width > 0 "
          "&& el.selectionOverlayRect.height > 0 && el.showFloatingPrompt"),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.hasSelection()"),
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(300, 300)),
      ClickMouse(),
      CheckJsResultAt(kOverlayWebContentsId, kOverlay,
                      "el => el.showFloatingPrompt"),
      CheckJsResultAt(kOverlayWebContentsId, kRenderer,
                      "el => el.selectedRegions.length === 1"),
      CheckResult([this]() { return GetController()->state(); },
                  OverlayBaseController::State::kOverlay),
      DragMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(400, 400)),
      CheckJsResultAt(kOverlayWebContentsId, kOverlay,
                      "el => el.showFloatingPrompt"),
      CheckJsResultAt(kOverlayWebContentsId, kRenderer,
                      "el => el.selectedRegions.length === 1"),
      CheckResult([this]() { return GetController()->state(); },
                  OverlayBaseController::State::kOverlay),
      MoveMouseTo(kOverlayWebContentsId, kCloseButton), ClickMouse(),
      WaitForHide(OverlayBaseController::kOverlayId));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithPrompt,
                       CornerSliderRetainsFocusOnSliderChange) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kSelectionOverlay = {"selection-overlay-app",
                                       "glic-selection-overlay"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithSelection(selection::InteractionOptions::New(
            /*hide_handles=*/false, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kSelectionOverlay,
                        "el => el.shadowRoot.activeElement === "
                        "el.shadowRoot.querySelector('#promptInput')"),
      ExecuteJsAt(kOverlayWebContentsId, kSelectionOverlay,
                  "el => {"
                  "  const renderer = "
                  "      el.shadowRoot.querySelector('#postSelectionRenderer');"
                  "  const slider = "
                  "renderer.shadowRoot.querySelector('#topLeftSlider');"
                  "  slider.focus();"
                  "  slider.value = String(Number(slider.value) + 1);"
                  "  slider.dispatchEvent(new Event('change'));"
                  "}"),
      WaitForJsResultAt(
          kOverlayWebContentsId, kSelectionOverlay,
          "async el => {"
          "  await el.updateComplete;"
          "  const renderer = "
          "      el.shadowRoot.querySelector('#postSelectionRenderer');"
          "  const slider = "
          "renderer.shadowRoot.querySelector('#topLeftSlider');"
          "  return renderer.shadowRoot.activeElement === slider;"
          "}"));
}

// Submitting a prompt from the overlay closes the overlay and opens the panel
// with the prompt and the selected region. The panel must not then try to take
// over the closed overlay. Check: the overlay stays closed, the panel's capture
// is off, and clicking "+" in the panel afterwards starts a new capture
// normally.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithPrompt,
                       SubmitPromptFromPageSessionDoesNotHandOff) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};
  const DeepQuery kCaptureButton = {"#captureRegionBtn"};
  const DeepQuery kCaptureResults = {"#captureRegionResultList"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithImageSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.selectedRegions.length === 1"),
      WaitForPageContext(kOverlayWebContentsId), Do([this]() {
        static_cast<selection::SelectionOverlayPageHandler*>(GetController())
            ->SubmitPrompt("Explain this region");
      }),
      WaitForHide(OverlayBaseController::kOverlayId),
      WaitForAndInstrumentGlic(GlicInstrumentMode::kHostAndContents),
      WaitForJsResultAt(kGlicContentsElementId, {"#invocationLog"},
                        "el => el.textContent.includes('Explain this region')"),
      CheckJsResultAt(kGlicContentsElementId, DeepQuery{"#invocationLog"},
                      "el => el.textContent.includes('pendingRegion')"),
      // The panel was not asked to take over: its "+" button is off and its
      // capture list is empty.
      CheckJsResultAt(kGlicContentsElementId, kCaptureButton,
                      "el => !el.hasAttribute('pressed')"),
      CheckJsResultAt(kGlicContentsElementId, kCaptureResults,
                      "el => el.innerText.trim() === ''"),
      CheckResult([this]() { return GetController()->state(); },
                  OverlayBaseController::State::kOff),
      ClickMockGlicElement(kCaptureButton),
      WaitForShow(OverlayBaseController::kOverlayId));
}

// The submit button stays disabled, with a tooltip, until the page context is
// in. The page's content is held back so the overlay shows without it.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithPrompt,
                       SubmitDisabledUntilPageContext) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};
  const DeepQuery kSelectionOverlay = {"selection-overlay-app",
                                       "glic-selection-overlay"};
  std::unique_ptr<optimization_guide::NoResponseAIPageContentAgent> apc_agent;
  auto check_submit_button = [](bool disabled, int title_id) {
    return base::StrCat(
        {"el => { const button = "
         "el.shadowRoot.querySelector('#submitPromptButton'); "
         "return !button.hidden && button.disabled === ",
         disabled ? "true" : "false", " && button.title === ",
         base::GetQuotedJSONString(l10n_util::GetStringUTF8(title_id)), "; }"});
  };

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this, &apc_agent]() {
        apc_agent =
            std::make_unique<optimization_guide::NoResponseAIPageContentAgent>(
                browser()
                    ->tab_strip_model()
                    ->GetActiveWebContents()
                    ->GetPrimaryMainFrame());
        ShowWithImageSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.selectedRegions.length === 1"),
      Do([&apc_agent]() { apc_agent->WaitForRequest(); }),
      ExecuteJsAt(kOverlayWebContentsId, kSelectionOverlay,
                  "el => {"
                  "  const input = el.shadowRoot.querySelector('#promptInput');"
                  "  input.value = 'Explain this region';"
                  "  input.dispatchEvent(new Event('input'));"
                  "}"),
      WaitForJsResultAt(
          kOverlayWebContentsId, kSelectionOverlay,
          check_submit_button(true, IDS_GLIC_SELECTION_FETCHING_PAGE_CONTENT)),
      Do([&apc_agent]() { apc_agent->Respond(); }),
      WaitForJsResultAt(
          kOverlayWebContentsId, kSelectionOverlay,
          check_submit_button(false, IDS_GLIC_SELECTION_SUBMIT_PROMPT)),
      ExecuteJsAt(kOverlayWebContentsId, kSelectionOverlay,
                  "el => el.shadowRoot.querySelector('#submitPromptButton')"
                  "    .click()",
                  ExecuteJsMode::kFireAndForget),
      WaitForHide(OverlayBaseController::kOverlayId),
      WaitForAndInstrumentGlic(GlicInstrumentMode::kHostAndContents),
      WaitForJsResultAt(kGlicContentsElementId, {"#invocationLog"},
                        "el => el.textContent.includes('Explain this region')"),
      CheckJsResultAt(kGlicContentsElementId, DeepQuery{"#invocationLog"},
                      "el => el.textContent.includes('pendingRegion')"));
}

// A session that started on a text selection sends its prompt without the
// region: `GlicSelectionObserver` sends the text when the panel opens, so the
// panel shows one chip.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithPrompt,
                       SubmitPromptFromTextSelectionSendsNoRegion) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.selectedRegions.length === 1"),
      WaitForPageContext(kOverlayWebContentsId), Do([this]() {
        static_cast<selection::SelectionOverlayPageHandler*>(GetController())
            ->SubmitPrompt("Explain this region");
      }),
      WaitForHide(OverlayBaseController::kOverlayId),
      WaitForAndInstrumentGlic(GlicInstrumentMode::kHostAndContents),
      WaitForJsResultAt(kGlicContentsElementId, {"#invocationLog"},
                        "el => el.textContent.includes('Explain this region')"),
      CheckJsResultAt(kGlicContentsElementId, DeepQuery{"#invocationLog"},
                      "el => !el.textContent.includes('pendingRegion')"));
}

// Once the user draws a region of their own on top of the text selection, the
// prompt goes out with the regions.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithPrompt,
                       SubmitPromptAfterDrawingOnTextSelectionSendsRegion) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.selectedRegions.length === 1"),
      WaitForPageContext(kOverlayWebContentsId), Do([this]() {
        static_cast<selection::SelectionOverlayPageHandler*>(GetController())
            ->AdjustRegion(selection::SelectedRegion::New(
                               base::UnguessableToken::Create(),
                               selection::RegionShape::NewRect(
                                   gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f))),
                           /*is_using_keyboard=*/true);
        static_cast<selection::SelectionOverlayPageHandler*>(GetController())
            ->SubmitPrompt("Explain this region");
      }),
      WaitForHide(OverlayBaseController::kOverlayId),
      WaitForAndInstrumentGlic(GlicInstrumentMode::kHostAndContents),
      WaitForJsResultAt(kGlicContentsElementId, {"#invocationLog"},
                        "el => el.textContent.includes('Explain this region')"),
      CheckJsResultAt(kGlicContentsElementId, DeepQuery{"#invocationLog"},
                      "el => el.textContent.includes('pendingRegion')"));
}

// When the panel is already open, a text session is handed to the panel, so
// submitting a prompt after drawing a region keeps the overlay up and does not
// re-send the region with the prompt.
IN_PROC_BROWSER_TEST_F(
    SelectionOverlayInteractiveTestWithPrompt,
    SubmitPromptAfterDrawingOnTextSelectionWithPanelOpenKeepsSession) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};
  const DeepQuery kCaptureButton = {"#captureRegionBtn"};
  const DeepQuery kContextResult = {"#additionalContextResult"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), OpenGlic(), Do([this]() {
        ShowWithSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.selectedRegions.length === 1"),
      WaitForPageContext(kOverlayWebContentsId), Do([this]() {
        static_cast<selection::SelectionOverlayPageHandler*>(GetController())
            ->AdjustRegion(selection::SelectedRegion::New(
                               base::UnguessableToken::Create(),
                               selection::RegionShape::NewRect(
                                   gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f))),
                           /*is_using_keyboard=*/true);
      }),
      WaitForJsResultAt(kGlicContentsElementId, kCaptureButton,
                        "el => el.hasAttribute('pressed')"),
      WaitForJsResultAt(kGlicContentsElementId, kContextResult,
                        "el => el.innerText.includes('Region: ')"),
      Do([this]() {
        static_cast<selection::SelectionOverlayPageHandler*>(GetController())
            ->SubmitPrompt("Explain this region");
      }),
      WaitForJsResultAt(kGlicContentsElementId, {"#invocationLog"},
                        "el => el.textContent.includes('Explain this region')"),
      CheckJsResultAt(kGlicContentsElementId, DeepQuery{"#invocationLog"},
                      "el => !el.textContent.includes('pendingRegion')"),
      CheckResult([this]() { return GetController()->state(); },
                  OverlayBaseController::State::kOverlay));
}

namespace {

class SelectionOverlayInteractiveTestWithPromptNoRegion
    : public SelectionOverlayInteractiveTestWithPrompt {
 public:
  SelectionOverlayInteractiveTestWithPromptNoRegion() {
    // The kill switch is file-local to the controller, so disable it by name.
    feature_list_.InitFromCommandLine(
        /*enable_features=*/"",
        /*disable_features=*/"GlicSelectionOverlaySendRegionWithPrompt");
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

}  // namespace

// With the kill switch off, the prompt goes out without the region.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithPromptNoRegion,
                       SubmitPromptSendsNoRegion) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithImageSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.selectedRegions.length === 1"),
      WaitForPageContext(kOverlayWebContentsId), Do([this]() {
        static_cast<selection::SelectionOverlayPageHandler*>(GetController())
            ->SubmitPrompt("Explain this region");
      }),
      WaitForHide(OverlayBaseController::kOverlayId),
      WaitForAndInstrumentGlic(GlicInstrumentMode::kHostAndContents),
      WaitForJsResultAt(kGlicContentsElementId, {"#invocationLog"},
                        "el => el.textContent.includes('Explain this region')"),
      CheckJsResultAt(kGlicContentsElementId, DeepQuery{"#invocationLog"},
                      "el => !el.textContent.includes('pendingRegion')"));
}

namespace {

class SelectionOverlayInteractiveTestWithInlineFulfillment
    : public SelectionOverlayInteractiveTest {
 public:
  SelectionOverlayInteractiveTestWithInlineFulfillment() {
    feature_list_.InitFromCommandLine(
        /*enable_features=*/
        "GlicSelectionOverlayPrompt,GlicSelectionSmallChip,GlicSelectionPrompt,"
        "StaticSelectionSuggestions,QuickAnswersSelectionSuggestions",
        /*disable_features=*/"");
  }

 protected:
  const DeepQuery kSelectionOverlay = {"selection-overlay-app",
                                       "glic-selection-overlay"};

  // Has the model answer the next Quick Answers request with `answer`.
  void SetExplanation(std::string_view answer) {
    optimization_guide::proto::QuickAnswersResponse response_msg;
    response_msg.set_answer(std::string(answer));
    optimization_guide::proto::Any any;
    any.set_value(response_msg.SerializeAsString());
    any.set_type_url(
        base::StrCat({"type.googleapis.com/", response_msg.GetTypeName()}));
    OptimizationGuideKeyedServiceFactory::GetForProfile(browser()->GetProfile())
        ->AddExecutionResultForTesting(
            optimization_guide::ModelBasedCapabilityKey::kQuickAnswers,
            optimization_guide::OptimizationGuideModelExecutionResult(
                std::move(any), nullptr));
  }

  // Selects text on a new page and waits for the small chip to show on it.
  auto ShowSmallChip(ui::ElementIdentifier tab) {
    // Text for the user to select. `width/height: fit-content` on `html`,
    // `body`, and `p` ensures `SelectAll()`'s range bounding box wraps the
    // paragraph rather than the full quirks-mode viewport.
    static constexpr char kAddTextJs[] =
        "() => { document.body.innerHTML = '<style>html, body, p { width: "
        "fit-content; height: fit-content; }</style><p>Explain this sentence "
        "please</p>'; }";

    return Steps(
        InstrumentTab(tab), Do([this] {
          optimization_guide::proto::QuickAnswersMetadata qa_metadata;
          qa_metadata.set_is_eligible(true);
          optimization_guide::OptimizationMetadata metadata;
          metadata.set_any_metadata(
              optimization_guide::AnyWrapProto(qa_metadata));
          OptimizationGuideKeyedServiceFactory::GetForProfile(
              browser()->GetProfile())
              ->AddHintForTesting(
                  GetEmptyDocURL(),
                  optimization_guide::proto::OptimizationType::QUICK_ANSWERS,
                  metadata);
        }),
        NavigateWebContents(tab, GetEmptyDocURL()), ExecuteJs(tab, kAddTextJs),
        // Focus the page and select the text. The small chip shows up on it.
        // Use FocusElement() instead of an OS mouse click so the click's
        // asynchronous kMouseDown input observer task does not dismiss the
        // selection widget right as SelectAll() shows it.
        WaitForWebContentsPainted(tab),
        ObserveState(
            kTabResizeSettled,
            [this]() {
              return browser()->tab_strip_model()->GetActiveWebContents();
            }),
        WaitForState(kTabResizeSettled, true),
        StopObservingState(kTabResizeSettled), FocusElement(tab), Do([this] {
          browser()->tab_strip_model()->GetActiveWebContents()->SelectAll();
        }),
        // The chip is its own widget, outside the browser's context.
        InAnyContext(WaitForShow(
            GlicSelectionWidgetDelegate::kAskGeminiButtonElementId)));
  }

  auto OpenOverlayFromSmallChip(ui::ElementIdentifier tab,
                                ui::ElementIdentifier overlay) {
    const DeepQuery kOverlayApp = {"selection-overlay-app"};
    return Steps(
        ShowSmallChip(tab),
        InAnyContext(PressButton(
            GlicSelectionWidgetDelegate::kAskGeminiButtonElementId)),
        // The overlay opens on the selected text.
        WaitForShow(OverlayBaseController::kOverlayId),
        InstrumentNonTabWebView(overlay, OverlayBaseController::kOverlayId),
        WaitForJsResultAt(overlay, kOverlayApp,
                          "el => Boolean(el.getScreenshotForTesting())"),
        WaitForElementVisible(overlay, kSelectionOverlay));
  }

  auto OpenExplainCard(ui::ElementIdentifier tab,
                       ui::ElementIdentifier overlay) {
    return Steps(
        OpenOverlayFromSmallChip(tab, overlay),
        WaitForJsResultAt(overlay, kSelectionOverlay, kClickExplainChipJs));
  }

  // Clicks the Explain chip. Returns whether there was one.
  static constexpr char kClickExplainChipJs[] = R"js(
      el => {
        const chip = [...el.shadowRoot.querySelectorAll('.action-chip')].find(
            c => c.querySelector('.chip-label')?.textContent === 'Explain');
        chip?.click();
        return !!chip;
      }
    )js";

 private:
  base::test::ScopedFeatureList feature_list_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithInlineFulfillment,
                       ClickExplainChipShowsCard) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  static constexpr char kExpectedExplanation[] =
      "An explanation of your selection.";
  SetExplanation(kExpectedExplanation);

  static constexpr char kCardTextJs[] = R"js(
    el => el.shadowRoot.querySelector(
        '#inlineFulfillmentHost > glic-explain-fulfillment .explanation')
        ?.textContent
  )js";
  static constexpr char kChipsHiddenJs[] = R"js(
    el => getComputedStyle(
        el.shadowRoot.querySelector('.action-chips-row')).display === 'none'
  )js";

  RunTestSequence(
      OpenExplainCard(kActiveTab, kOverlayWebContentsId),
      // The card shows the explanation in place of the chips.
      WaitForJsResultAt(kOverlayWebContentsId, kSelectionOverlay, kCardTextJs,
                        kExpectedExplanation),
      CheckJsResultAt(kOverlayWebContentsId, kSelectionOverlay, kChipsHiddenJs),
      // The overlay stays up for inline fulfillment.
      CheckResult(GetOverlayVisibilityAt(0), true));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithInlineFulfillment,
                       FirstExplainShowsFreBeforeCard) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  static constexpr char kExpectedExplanation[] =
      "An explanation of your selection.";
  SetFreAccepted(false);
  SetExplanation(kExpectedExplanation);

  static constexpr char kCardTextJs[] = R"js(
    el => el.shadowRoot.querySelector(
        '#inlineFulfillmentHost > glic-explain-fulfillment .explanation')
        ?.textContent
  )js";
  static constexpr char kCardShownJs[] = R"js(
    el => !!el.shadowRoot.querySelector(
        '#inlineFulfillmentHost > glic-explain-fulfillment')
  )js";

  RunTestSequence(
      OpenExplainCard(kActiveTab, kOverlayWebContentsId),
      // The FRE dialog is its own widget, outside the browser's context.
      InAnyContext(WaitForShow(ExplainSuggestionFre::kAllowButtonElementId)),
      // The chips stay until the user allows.
      CheckJsResultAt(kOverlayWebContentsId, kSelectionOverlay, kCardShownJs,
                      false),
      InAnyContext(PressButton(ExplainSuggestionFre::kAllowButtonElementId)),
      // Allowing records consent and shows the card.
      WaitForJsResultAt(kOverlayWebContentsId, kSelectionOverlay, kCardTextJs,
                        kExpectedExplanation),
      CheckResult(
          [this] {
            return browser()->GetProfile()->GetPrefs()->GetBoolean(
                prefs::kGlicQuickAnswersFreAccepted);
          },
          true),
      CheckResult(GetOverlayVisibilityAt(0), true));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithInlineFulfillment,
                       CancellingFreKeepsChips) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  SetFreAccepted(false);

  static constexpr char kCardShownJs[] = R"js(
    el => !!el.shadowRoot.querySelector(
        '#inlineFulfillmentHost > glic-explain-fulfillment')
  )js";
  static constexpr char kChipsShownJs[] = R"js(
    el => getComputedStyle(
        el.shadowRoot.querySelector('.action-chips-row')).display !== 'none'
  )js";

  RunTestSequence(
      OpenExplainCard(kActiveTab, kOverlayWebContentsId),
      InAnyContext(WaitForShow(ExplainSuggestionFre::kCancelButtonElementId),
                   PressButton(ExplainSuggestionFre::kCancelButtonElementId),
                   WaitForHide(ExplainSuggestionFre::kCancelButtonElementId)),
      // No card, and the overlay stays up with its chips.
      CheckJsResultAt(kOverlayWebContentsId, kSelectionOverlay, kCardShownJs,
                      false),
      CheckJsResultAt(kOverlayWebContentsId, kSelectionOverlay, kChipsShownJs),
      CheckResult(
          [this] {
            return browser()->GetProfile()->GetPrefs()->GetBoolean(
                prefs::kGlicQuickAnswersFreAccepted);
          },
          false),
      CheckResult(GetOverlayVisibilityAt(0), true),
      // Clicking Explain again asks again.
      WaitForJsResultAt(kOverlayWebContentsId, kSelectionOverlay,
                        kClickExplainChipJs),
      InAnyContext(WaitForShow(ExplainSuggestionFre::kCancelButtonElementId)));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithPrompt,
                       ClickActionChipWithRegionSendsPromptAndRegion) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kSelectionOverlay = {"selection-overlay-app",
                                       "glic-selection-overlay"};

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithImageSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForPageContext(kOverlayWebContentsId),
      WaitForJsResultAt(
          kOverlayWebContentsId, kSelectionOverlay,
          "el => Array.from(el.shadowRoot.querySelectorAll('.action-chip'))"
          "    .some(c => c.querySelector('.chip-label')?.textContent === "
          "'Summarize')"),
      ExecuteJsAt(
          kOverlayWebContentsId, kSelectionOverlay,
          "el => {"
          "  const chips = "
          "Array.from(el.shadowRoot.querySelectorAll('.action-chip'));"
          "  chips.find(c => c.querySelector('.chip-label')?.textContent === "
          "'Summarize').click();"
          "}",
          ExecuteJsMode::kFireAndForget),
      WaitForHide(OverlayBaseController::kOverlayId),
      WaitForAndInstrumentGlic(GlicInstrumentMode::kHostAndContents),
      WaitForJsResultAt(kGlicContentsElementId, {"#invocationLog"},
                        "el => el.textContent.includes('Summarize')"),
      CheckJsResultAt(kGlicContentsElementId, DeepQuery{"#invocationLog"},
                      "el => el.textContent.includes('\"autoSubmit\": true') "
                      "&& el.textContent.includes('pendingRegion')"));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithInlineFulfillment,
                       ClickCardAskGeminiOpensSidePanel) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kAskGemini = {
      "selection-overlay-app", "glic-selection-overlay",
      "#inlineFulfillmentHost > glic-explain-fulfillment > .ask-gemini"};

  RunTestSequence(
      OpenExplainCard(kActiveTab, kOverlayWebContentsId),
      WaitForElementVisible(kOverlayWebContentsId, kAskGemini),
      ClickElement(kOverlayWebContentsId, kAskGemini,
                   ExecuteJsMode::kFireAndForget),
      WaitForHide(OverlayBaseController::kOverlayId),
      // Glic opens in the side panel with the selected text context and without
      // auto-submitting a prompt.
      WaitForShow(kSidePanelElementId),
      InAnyContext(WaitForShow(kGlicViewElementId)),
      WaitForAndInstrumentGlic(GlicInstrumentMode::kHostAndContents),
      WaitForJsResultAt(kGlicContentsElementId,
                        DeepQuery{"#additionalContextResult"},
                        "el => el.innerText.includes("
                        "'MIME Type: application/x-glic-selection')"),
      CheckJsResultAt(kGlicContentsElementId, DeepQuery{"#invocationLog"},
                      "el => !el.textContent.includes('autoSubmit') && "
                      "!el.textContent.includes('pendingRegion')"));
}

namespace {

class FakeExplainSuggestionTool : public ::selection::SuggestionTool {
 public:
  explicit FakeExplainSuggestionTool(tabs::TabInterface* tab) : tab_(tab) {
    QueueServerResponse();
  }
  ~FakeExplainSuggestionTool() override = default;

  ToolId GetToolId() const override {
    return optimization_guide::proto::SMART_SELECTION_TOOL_QUICK_ANSWERS;
  }
  bool IsAllowedForEndpoint(
      ::selection::mojom::PromptEndpointId) const override {
    return true;
  }

  std::unique_ptr<::selection::Suggestion> CreateSuggestion(
      const ::selection::PageContextWithSelection& context,
      const optimization_guide::proto::SmartSelectionSuggestion&
          server_suggestion) override {
    QueueServerResponse();
    return std::make_unique<ExplainSuggestion>(
        *tab_, optimization_guide::proto::QuickAnswersRequest());
  }

 private:
  void QueueServerResponse() {
    optimization_guide::proto::SmartSelectionSuggestionsResponse response;
    auto* suggestion = response.add_suggestions();
    suggestion->set_tool(
        optimization_guide::proto::SMART_SELECTION_TOOL_QUICK_ANSWERS);
    suggestion->set_label("Explain");
    optimization_guide::proto::Any any;
    any.set_value(response.SerializeAsString());
    any.set_type_url(
        base::StrCat({"type.googleapis.com/", response.GetTypeName()}));
    OptimizationGuideKeyedServiceFactory::GetForProfile(tab_->GetProfile())
        ->AddExecutionResultForTesting(
            optimization_guide::ModelBasedCapabilityKey::
                kSmartSelectionSuggestions,
            optimization_guide::OptimizationGuideModelExecutionResult(
                std::move(any), nullptr));
  }

  raw_ptr<tabs::TabInterface> tab_;
};

class SelectionOverlayInteractiveTestWithExplainRegion
    : public SelectionOverlayInteractiveTest {
 public:
  SelectionOverlayInteractiveTestWithExplainRegion() {
    feature_list_.InitWithFeatures(
        {features::kGlicSelectionOverlayPrompt,
         ::selection::kSmartSelectionServerSuggestions},
        {});
  }

  void SetUpOnMainThread() override {
    SelectionOverlayInteractiveTest::SetUpOnMainThread();
    tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
    fake_tool_ = std::make_unique<FakeExplainSuggestionTool>(tab);
    if (auto* service = ::selection::SuggestionService::From(tab)) {
      service->RegisterTool(fake_tool_.get());
    }
  }

  void TearDownOnMainThread() override {
    tabs::TabInterface* tab = browser()->tab_strip_model()->GetTabAtIndex(0);
    if (tab && fake_tool_) {
      if (auto* service = ::selection::SuggestionService::From(tab)) {
        service->UnregisterTool(fake_tool_.get());
      }
    }
    fake_tool_.reset();
    SelectionOverlayInteractiveTest::TearDownOnMainThread();
  }

 protected:
  const DeepQuery kSelectionOverlay = {"selection-overlay-app",
                                       "glic-selection-overlay"};

  void SetExplanation(std::string_view answer) {
    optimization_guide::proto::QuickAnswersResponse response_msg;
    response_msg.set_answer(std::string(answer));
    optimization_guide::proto::Any any;
    any.set_value(response_msg.SerializeAsString());
    any.set_type_url(
        base::StrCat({"type.googleapis.com/", response_msg.GetTypeName()}));
    OptimizationGuideKeyedServiceFactory::GetForProfile(browser()->GetProfile())
        ->AddExecutionResultForTesting(
            optimization_guide::ModelBasedCapabilityKey::kQuickAnswers,
            optimization_guide::OptimizationGuideModelExecutionResult(
                std::move(any), nullptr));
  }

  static constexpr char kClickExplainChipJs[] = R"js(
      el => {
        const chip = [...el.shadowRoot.querySelectorAll('.action-chip')].find(
            c => c.querySelector('.chip-label')?.textContent === 'Explain');
        chip?.click();
        return !!chip;
      }
    )js";

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<FakeExplainSuggestionTool> fake_tool_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithExplainRegion,
                       ClickCardAskGeminiWithRegionSendsRegion) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kExplanationParagraph = {
      "selection-overlay-app", "glic-selection-overlay",
      "#inlineFulfillmentHost > glic-explain-fulfillment > .content > "
      ".explanation > p"};
  const DeepQuery kAskGemini = {
      "selection-overlay-app", "glic-selection-overlay",
      "#inlineFulfillmentHost > glic-explain-fulfillment > .ask-gemini"};

  SetExplanation("An explanation of your region.");

  RunTestSequence(
      LoadPageAndWaitForPaint(kActiveTab), Do([this]() {
        ShowWithImageSelection(selection::InteractionOptions::New(
            /*hide_handles=*/true, /*skip_intro_animation=*/true));
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForPageContext(kOverlayWebContentsId),
      WaitForJsResultAt(kOverlayWebContentsId, kSelectionOverlay,
                        kClickExplainChipJs),
      WaitForElementVisible(kOverlayWebContentsId, kExplanationParagraph),
      WaitForElementVisible(kOverlayWebContentsId, kAskGemini),
      ClickElement(kOverlayWebContentsId, kAskGemini,
                   ExecuteJsMode::kFireAndForget),
      WaitForHide(OverlayBaseController::kOverlayId),
      WaitForAndInstrumentGlic(GlicInstrumentMode::kHostAndContents),
      WaitForJsResultAt(kGlicContentsElementId, {"#invocationLog"},
                        "el => el.textContent.includes('pendingRegion')"),
      CheckJsResultAt(kGlicContentsElementId, DeepQuery{"#invocationLog"},
                      "el => el.textContent.includes('\"autoSubmit\": false') "
                      "&& !el.textContent.includes('\"prompts\"')"));

  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.ExplainChipShown"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.ExplainChipClicked"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.CardAskGeminiClicked"),
            1);
  histogram_tester.ExpectTotalCount("SmartSelection.QuickAnswers.AnswerLatency",
                                    1);
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.QuickAnswers.AnswerLength", 30, 1);
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.QuickAnswers.AnswerWordCount", 5, 1);
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.QuickAnswers.SearchLinksCount", 0, 1);
}

// With the side panel open, the small chip starts a capture session through
// the web client. The session pre-selects the text selection and treats it
// like the other small chip paths: no handles, opens in post-selection state,
// and no duplicate screenshot region sent to the panel (b:575500214).
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithInlineFulfillment,
                       SmallChipWithSidePanelOpenKeepsTextSelection) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kHasPageContext);
  const DeepQuery kRenderer = {"selection-overlay-app",
                               "glic-selection-overlay",
                               "post-selection-renderer"};

  RunTestSequence(
      OpenGlic(), OpenOverlayFromSmallChip(kActiveTab, kOverlayWebContentsId),
      // One region around the text selection.
      WaitForJsResultAt(kOverlayWebContentsId, kRenderer,
                        "el => el.selectedRegions.length === 1"),
      CheckJsResultAt(kOverlayWebContentsId, kSelectionOverlay,
                      "el => el.hideHandles && el.skipIntroAnimation && "
                      "el.sidePanelOpen"),
      PollState(kHasPageContext,
                [this]() {
                  return GetController() &&
                         GetController()->HasPageContextForTesting();
                }),
      WaitForState(kHasPageContext, true),
      CheckJsResultAt(kGlicContentsElementId,
                      DeepQuery{"#additionalContextResult"},
                      "el => !el.innerText.includes('Region: ')"));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithInlineFulfillment,
                       ClickSettingsButtonOpensInlineCueMenuSettings) {
  base::UserActionTester user_action_tester;
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kSettingsButton = {
      "selection-overlay-app", "glic-selection-overlay", "#settingsButton"};

  RunTestSequence(
      OpenOverlayFromSmallChip(kActiveTab, kOverlayWebContentsId),
      WaitForElementVisible(kOverlayWebContentsId, kSettingsButton),
      ClickElement(kOverlayWebContentsId, kSettingsButton,
                   ExecuteJsMode::kFireAndForget),
      WaitForHide(OverlayBaseController::kOverlayId),
      EnsureNotPresent(toasts::ToastView::kToastViewId),
      CheckResult([this]() { return browser()->tab_strip_model()->count(); },
                  2),
      CheckResult(
          [this]() {
            return browser()
                ->tab_strip_model()
                ->GetActiveWebContents()
                ->GetVisibleURL();
          },
          GURL("chrome://settings/ai/inlineCueMenu")));
  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.SettingsClicked"),
            1);
}

class SelectionOverlayInteractiveTestWithDogfoodFeedback
    : public SelectionOverlayInteractiveTestWithInlineFulfillment {
 public:
  SelectionOverlayInteractiveTestWithDogfoodFeedback() {
    feature_list_.InitAndEnableFeatureWithParameters(
        features::kGlicSelectionOverlayDogfoodFeedback,
        {{features::kGlicSelectionOverlayDogfoodFeedbackUrl.name,
          "https://example.com/feedback"}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithDogfoodFeedback,
                       ClickDogfoodFeedbackButtonOpensUrlInNewTab) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  DownloadPrefs::FromBrowserContext(browser()->GetProfile())
      ->SetDownloadPath(temp_dir.GetPath());

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kDogfoodFeedbackButton = {"selection-overlay-app",
                                            "glic-selection-overlay",
                                            "#dogfoodFeedbackButton"};

  RunTestSequence(
      OpenOverlayFromSmallChip(kActiveTab, kOverlayWebContentsId),
      WaitForElementVisible(kOverlayWebContentsId, kDogfoodFeedbackButton),
      ObserveState(kActiveTabChanged, browser()->tab_strip_model()),
      ClickElement(kOverlayWebContentsId, kDogfoodFeedbackButton,
                   ExecuteJsMode::kFireAndForget),
      WaitForHide(OverlayBaseController::kOverlayId),
      WaitForState(kActiveTabChanged, true),
      CheckResult([this]() { return browser()->tab_strip_model()->count(); },
                  2),
      CheckResult(
          [this]() {
            return browser()
                ->tab_strip_model()
                ->GetActiveWebContents()
                ->GetVisibleURL();
          },
          GURL("https://example.com/feedback")),
      CheckResult(
          [&]() {
            return base::PathExists(
                temp_dir.GetPath().AppendASCII("smart_selection_feedback.zip"));
          },
          true));
}

namespace {

class SelectionOverlayInteractiveTestWithHoverPrewarm
    : public SelectionOverlayInteractiveTestWithInlineFulfillment {
 public:
  SelectionOverlayInteractiveTestWithHoverPrewarm() {
    // The feature is only declared in selection_overlay_controller.cc.
    feature_list_.InitFromCommandLine(
        /*enable_features=*/"GlicSelectionOverlayHoverPrewarm",
        /*disable_features=*/"");
  }

  void SetUpOnMainThread() override {
    SelectionOverlayInteractiveTestWithInlineFulfillment::SetUpOnMainThread();
    creation_subscription_ = content::RegisterWebContentsCreationCallback(
        base::BindLambdaForTesting([this](content::WebContents* contents) {
          created_contents_.push_back(contents->GetWeakPtr());
        }));
  }

  void TearDownOnMainThread() override {
    creation_subscription_ = {};
    SelectionOverlayInteractiveTestWithInlineFulfillment::
        TearDownOnMainThread();
  }

 protected:
  content::WebContents* GetPrewarmedContents() {
    for (const auto& contents : created_contents_) {
      if (contents && GetController()->IsPrewarmedOverlay(contents.get())) {
        return contents.get();
      }
    }
    return nullptr;
  }

  bool HasPrewarm() { return GetPrewarmedContents() != nullptr; }

 private:
  base::test::ScopedFeatureList feature_list_;
  base::CallbackListSubscription creation_subscription_;
  std::vector<base::WeakPtr<content::WebContents>> created_contents_;
};

// Hovering the chip prewarms the overlay, and Ask Gemini shows the prewarmed
// overlay instead of loading a new one.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithHoverPrewarm,
                       HoverPrewarmsAndAskGeminiAdoptsIt) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kHasPrewarm);
  base::WeakPtr<content::WebContents> prewarmed;

  RunTestSequence(
      ShowSmallChip(kActiveTab),
      InAnyContext(
          MoveMouseTo(GlicSelectionWidgetDelegate::kAskGeminiButtonElementId)),
      PollState(kHasPrewarm, [this]() { return HasPrewarm(); }),
      WaitForState(kHasPrewarm, true), Do([this, &prewarmed]() {
        prewarmed = GetPrewarmedContents()->GetWeakPtr();
      }),
      InAnyContext(
          PressButton(GlicSelectionWidgetDelegate::kAskGeminiButtonElementId)),
      WaitForShow(OverlayBaseController::kOverlayId),
      CheckResult(
          [this, &prewarmed]() {
            return prewarmed && GetController()
                                        ->GetOverlayWebViewForTesting()
                                        ->GetWebContents() == prewarmed.get();
          },
          true),
      // The adopted overlay still gets its screenshot.
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, {"selection-overlay-app"},
                        "el => Boolean(el.getScreenshotForTesting())"));
}

// Dismissing the chip, here with Esc on the page, drops the prewarm.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithHoverPrewarm,
                       DismissingChipDropsPrewarm) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kHasPrewarm);
  base::WeakPtr<content::WebContents> prewarmed;

  RunTestSequence(
      ShowSmallChip(kActiveTab),
      InAnyContext(
          MoveMouseTo(GlicSelectionWidgetDelegate::kAskGeminiButtonElementId)),
      PollState(kHasPrewarm, [this]() { return HasPrewarm(); }),
      WaitForState(kHasPrewarm, true), Do([this, &prewarmed]() {
        prewarmed = GetPrewarmedContents()->GetWeakPtr();
      }),
      SendKeyPress(kActiveTab, ui::VKEY_ESCAPE),
      InAnyContext(
          WaitForHide(GlicSelectionWidgetDelegate::kAskGeminiButtonElementId)),
      // Dropped and destroyed with the chip, not later by the prewarm's own
      // timeout.
      CheckResult([this, &prewarmed]() { return !prewarmed && !HasPrewarm(); },
                  true));
}

// Clicking the chip without a hover prewarm clears stored focus during
// screenshot capture so dismissing the chip does not refocus the page, and
// closing during screenshot capture restores focus to the page.
IN_PROC_BROWSER_TEST_F(SelectionOverlayInteractiveTestWithHoverPrewarm,
                       ColdChipClickClearsStoredFocusDuringScreenshot) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);

  RunTestSequence(ShowSmallChip(kActiveTab), Do([this]() {
                    auto* contents_web_view =
                        BrowserElementsViews::From(browser())->RetrieveView(
                            kActiveContentsWebViewRetrievalId);
                    ASSERT_TRUE(contents_web_view);
                    contents_web_view->GetFocusManager()->StoreFocusedView(
                        /*clear_native_focus=*/true);
                  }),
                  InAnyContext(PressButton(
                      GlicSelectionWidgetDelegate::kAskGeminiButtonElementId)),
                  Do([this]() {
                    auto* contents_web_view =
                        BrowserElementsViews::From(browser())->RetrieveView(
                            kActiveContentsWebViewRetrievalId);
                    auto* focus_manager = contents_web_view->GetFocusManager();
                    ASSERT_EQ(GetController()->state(),
                              OverlayBaseController::State::kScreenshot);
                    EXPECT_FALSE(focus_manager->GetStoredFocusView());
                    focus_manager->RestoreFocusedView();
                    EXPECT_FALSE(focus_manager->GetFocusedView());
                    GetController()->Close();
                  }),
                  CheckViewProperty(ContentsWebView::kContentsWebViewElementId,
                                    &views::View::HasFocus, true));
}

}  // namespace

class SelectionOverlayInteractiveTestWithPromptBoxAndDogfoodFeedback
    : public SelectionOverlayInteractiveTestWithPrompt {
 public:
  SelectionOverlayInteractiveTestWithPromptBoxAndDogfoodFeedback() {
    feature_list_.InitAndEnableFeatureWithParameters(
        features::kGlicSelectionOverlayDogfoodFeedback,
        {{features::kGlicSelectionOverlayDogfoodFeedbackUrl.name,
          "https://example.com/feedback"}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    SelectionOverlayInteractiveTestWithPromptBoxAndDogfoodFeedback,
    ClickDogfoodFeedbackButtonOpensUrlInNewTab) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  DownloadPrefs::FromBrowserContext(browser()->GetProfile())
      ->SetDownloadPath(temp_dir.GetPath());

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);
  const DeepQuery kOverlayApp = {"selection-overlay-app"};
  const DeepQuery kSelectionOverlay = {"selection-overlay-app",
                                       "glic-selection-overlay"};
  const DeepQuery kDogfoodFeedbackButton = {"selection-overlay-app",
                                            "glic-selection-overlay",
                                            "#dogfoodFeedbackButton"};

  RunTestSequence(
      OpenGlic(), ClickMockGlicElement({"#captureRegionBtn"}),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kOverlayApp,
                        "el => el.getScreenshotForTesting() !== null"),
      WaitForElementVisible(kOverlayWebContentsId, kSelectionOverlay),
      WaitForJsResultAt(
          kOverlayWebContentsId, kSelectionOverlay,
          "el => el.isScreenshotRendered && el.selectionOverlayRect.width > 0 "
          "&& el.selectionOverlayRect.height > 0 && !el.showFloatingPrompt"),
      MoveMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(50, 50)),
      DragMouseTo(OverlayBaseController::kOverlayId,
                  GetPointWithOffset(150, 150)),
      WaitForElementVisible(kOverlayWebContentsId, kDogfoodFeedbackButton),
      ObserveState(kActiveTabChanged, browser()->tab_strip_model()),
      ClickElement(kOverlayWebContentsId, kDogfoodFeedbackButton,
                   ExecuteJsMode::kFireAndForget),
      WaitForHide(OverlayBaseController::kOverlayId),
      WaitForState(kActiveTabChanged, true),
      CheckResult([this]() { return browser()->tab_strip_model()->count(); },
                  2),
      CheckResult(
          [this]() {
            return browser()
                ->tab_strip_model()
                ->GetActiveWebContents()
                ->GetVisibleURL();
          },
          GURL("https://example.com/feedback")),
      CheckResult(
          [&]() {
            return base::PathExists(
                temp_dir.GetPath().AppendASCII("smart_selection_feedback.zip"));
          },
          true));
}

namespace {

class SelectionOverlayInteractiveScreenshotSizeCapTest
    : public SelectionOverlayInteractiveTest,
      public testing::WithParamInterface<bool> {
 public:
  SelectionOverlayInteractiveScreenshotSizeCapTest() {
    if (!GetParam()) {
      feature_list_.InitFromCommandLine(
          /*enable_features=*/"",
          /*disable_features=*/"GlicSelectionOverlayFullSizeScreenshot");
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

}  // namespace

IN_PROC_BROWSER_TEST_P(SelectionOverlayInteractiveScreenshotSizeCapTest,
                       ScreenshotSizeCap) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayWebContentsId);

  const DeepQuery kOverlayApp = {"selection-overlay-app"};
  bool feature_enabled = GetParam();

  RunTestSequence(
      OpenGlic(),
      // Request a 10x10 capture, which is smaller than a test window on the
      // bot.
      Do([this]() {
        auto* controller = SelectionOverlayController::FromTabWebContents(
            browser()->tab_strip_model()->GetActiveWebContents());
        ASSERT_TRUE(controller);
        auto options = mojom::TabContextOptions::New();
        options->viewport_screenshot = true;
        options->annotated_page_content = true;
        options->screenshot_collection_options.max_width = 10;
        options->screenshot_collection_options.max_height = 10;
        controller->Show(std::move(options),
                         ::selection::EntryPoint::kKeyboardShortcut);
      }),
      WaitForShow(OverlayBaseController::kOverlayId),
      InstrumentNonTabWebView(kOverlayWebContentsId,
                              OverlayBaseController::kOverlayId),
      WaitForJsResultAt(kOverlayWebContentsId, kOverlayApp,
                        "el => el.getScreenshotForTesting() !== null"),
      CheckJsResultAt(
          kOverlayWebContentsId, kOverlayApp,
          feature_enabled
              ? "el => el.getScreenshotForTesting().imageInfo.width > 10 && "
                "el.getScreenshotForTesting().imageInfo.height > 10"
              : "el => el.getScreenshotForTesting().imageInfo.width <= 10 && "
                "el.getScreenshotForTesting().imageInfo.height <= 10",
          true));
}

INSTANTIATE_TEST_SUITE_P(/*no prefix*/,
                         SelectionOverlayInteractiveScreenshotSizeCapTest,
                         testing::Bool());

}  // namespace glic
