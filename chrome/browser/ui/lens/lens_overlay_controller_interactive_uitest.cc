// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This class runs CUJ tests for lens overlay. These tests simulate input events
// and cannot be run in parallel.

#include "chrome/browser/ui/lens/lens_overlay_controller.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/autocomplete/chrome_aim_eligibility_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/lens/lens_overlay_gen204_controller.h"
#include "chrome/browser/ui/lens/lens_overlay_interactive_test_base.h"
#include "chrome/browser/ui/lens/lens_preselection_bubble.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/lens/test_lens_search_controller.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/toolbar_controller_util.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/toolbar/pinned_action_test_accessor.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions.h"
#include "chrome/browser/ui/views/toolbar/toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/toolbar_controller.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/browser/ui/views/user_education/impl/browser_feature_promo_preconditions.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "components/contextual_tasks/public/features.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/lens/lens_overlay_metrics.h"
#include "components/lens/lens_overlay_permission_utils.h"
#include "components/pdf/browser/pdf_document_helper.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/user_education/common/feature_promo/feature_promo_result.h"
#include "components/user_education/views/help_bubble_view.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/test/browser_test.h"
#include "media/base/media_switches.h"
#include "net/base/mock_network_change_notifier.h"
#include "net/base/network_change_notifier.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"

namespace lens {
class LensQueryFlowRouterTestApi {
 public:
  explicit LensQueryFlowRouterTestApi(LensQueryFlowRouter* router)
      : router_(router) {}

  auto* GetContextualSearchSessionHandle() {
    return router_->GetContextualSearchSessionHandle();
  }

 private:
  raw_ptr<LensQueryFlowRouter> router_;
};
}  // namespace lens

namespace {

class LensOverlayControllerCUJTest : public LensOverlayInteractiveTestBase {
 public:
  template <typename... Args>
  explicit LensOverlayControllerCUJTest(Args&&... args)
      : LensOverlayInteractiveTestBase(std::forward<Args>(args)...) {}
  ~LensOverlayControllerCUJTest() override = default;
};

class ParameterizedLensOverlayControllerCUJTest
    : public LensOverlayControllerCUJTest,
      public testing::WithParamInterface<bool> {
 public:
  ParameterizedLensOverlayControllerCUJTest() = default;
  ~ParameterizedLensOverlayControllerCUJTest() override = default;

  void SetUpFeatureList() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {lens::features::kLensOverlay, {}},
        {media::kContextMenuSearchForVideoFrame, {}},
        {lens::features::kLensOverlayContextualSearchbox,
         {{"use-pdfs-as-context", "true"}, {"auto-focus-searchbox", "false"}}}};
    std::vector<base::test::FeatureRef> disabled_features = {
        features::kNonBlockingOsClipboardReads};

    if (GetParam()) {
      enabled_features.push_back({features::kMenuSimplification, {}});
    } else {
      disabled_features.push_back(features::kMenuSimplification);
    }

    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }

  InteractiveTestApi::MultiStep OpenLensOverlayFromVideo() override {
    if (GetParam()) {
      DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
      DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kVideoIsPlaying);

      const GURL url = embedded_test_server()->GetURL(kDocumentWithVideo);
      const char kPlayVideo[] = "(el) => { el.play(); }";
      const DeepQuery kPathToVideo{"video"};
      constexpr char kMediaIsPlaying[] =
          "(el) => { return el.currentTime > 0.1 && !el.paused && !el.ended && "
          "el.readyState > 2; }";

      StateChange video_is_playing;
      video_is_playing.event = kVideoIsPlaying;
      video_is_playing.where = kPathToVideo;
      video_is_playing.test_function = kMediaIsPlaying;

      return Steps(
          InstrumentTab(kActiveTab), NavigateWebContents(kActiveTab, url),
          EnsurePresent(kActiveTab, kPathToVideo),
          WaitForWebContentsPainted(kActiveTab),
          WaitForWebContentsReady(kActiveTab, url),
          ExecuteJsAt(kActiveTab, kPathToVideo, kPlayVideo),
          WaitForStateChange(kActiveTab, video_is_playing),
          RightClickInWebContents(kActiveTab, kPathToVideo),
          WaitForShow(RenderViewContextMenu::kVideoFrameSubmenuItem),
          SelectMenuItem(RenderViewContextMenu::kVideoFrameSubmenuItem),
          WaitForShow(RenderViewContextMenu::kSearchForVideoFrameItem),
          SelectMenuItem(RenderViewContextMenu::kSearchForVideoFrameItem,
                         InputType::kMouse));
    } else {
      return LensOverlayControllerCUJTest::OpenLensOverlayFromVideo();
    }
  }
};

// This tests the following CUJ:
//  (1) User navigates to a website.
//  (2) User opens lens overlay.
//  (3) User clicks the "close" button to close lens overlay.
IN_PROC_BROWSER_TEST_F(LensOverlayControllerCUJTest, OpenAndClose) {
  WaitForTemplateURLServiceToLoad();
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);

  const GURL url = embedded_test_server()->GetURL(kDocumentWithNamedElement);

  // In kDocumentWithNamedElement.
  const DeepQuery kPathToBody{
      "body",
  };

  // In the lens overlay.
  const DeepQuery kPathToCloseButton{
      "lens-overlay-app",
      "#closeButton",
  };
  constexpr char kClickFn[] = "(el) => { el.click(); }";

  RunTestSequence(
      OpenLensOverlay(),

      // The overlay controller is an independent floating widget associated
      // with a tab rather than a browser window, so by convention gets its own
      // element context.
      InAnyContext(
          InstrumentNonTabWebView(kOverlayId,
                                  LensOverlayController::kOverlayId),
          WaitForWebContentsReady(
              kOverlayId, GURL(chrome::kChromeUILensOverlayUntrustedURL))),
      // Wait for the webview to finish loading to prevent re-entrancy.
      InSameContext(EnsurePresent(kOverlayId, kPathToCloseButton),
                    ExecuteJsAt(kOverlayId, kPathToCloseButton, kClickFn,
                                ExecuteJsMode::kFireAndForget),
                    WaitForHide(kOverlayId)));
}

// This tests the following CUJ:
//  (1) User navigates to a website.
//  (2) User opens lens overlay.
//  (3) User presses the escape key to close lens overlay.
IN_PROC_BROWSER_TEST_F(LensOverlayControllerCUJTest, EscapeKeyClose) {
  WaitForTemplateURLServiceToLoad();
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);

  const GURL url = embedded_test_server()->GetURL(kDocumentWithNamedElement);

  // In kDocumentWithNamedElement.
  const DeepQuery kPathToBody{
      "body",
  };

  const ui::Accelerator escape_key(ui::VKEY_ESCAPE, ui::EF_NONE);

  RunTestSequence(
      OpenLensOverlay(),

      // The overlay controller is an independent floating widget associated
      // with a tab rather than a browser window, so by convention gets its own
      // element context.
      InAnyContext(
          InstrumentNonTabWebView(kOverlayId,
                                  LensOverlayController::kOverlayId),
          WaitForWebContentsReady(
              kOverlayId, GURL(chrome::kChromeUILensOverlayUntrustedURL)),
          WaitForWebContentsPainted(kOverlayId)),
      // Wait for the webview to finish loading to prevent re-entrancy.
      InSameContext(WaitForShow(LensOverlayController::kOverlayId),
                    WaitForScreenshotRendered(kOverlayId)),
      FocusWebContents(kOverlayId), SendAccelerator(kOverlayId, escape_key),
      InAnyContext(WaitForHide(kOverlayId)));
}

// This tests the following CUJ:
//  (1) User navigates to a website.
//  (2) User opens lens overlay.
//  (3) User selects a region with text, which opens the Contextual Tasks
//      side panel.
//  (4) User presses CTRL+C while focused on the overlay.
//  (5) Detected text in the selected region is copied to the clipboard.
IN_PROC_BROWSER_TEST_F(LensOverlayControllerCUJTest, CopyKeyCommandCopies) {
  WaitForTemplateURLServiceToLoad();
  SidePanelUI::From(browser())->DisableAnimationsForTesting();
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kDetectedTextOptionsShown);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kTextCopiedState);

  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  auto top_left_point = base::BindLambdaForTesting([browser_view]() {
    return browser_view->GetContentsView()->GetBoundsInScreen().origin();
  });

  const DeepQuery kPathToSelectionOverlay{
      "lens-overlay-app",
      "lens-selection-overlay",
  };
  StateChange detected_text_options_shown;
  detected_text_options_shown.event = kDetectedTextOptionsShown;
  detected_text_options_shown.where = kPathToSelectionOverlay;
  detected_text_options_shown.test_function =
      "(el) => el.getShowDetectedTextContextMenuOptionsForTesting()";

  const ui::Accelerator ctrl_c_accelerator(ui::VKEY_C, ui::EF_CONTROL_DOWN);
  ui::ClipboardSequenceNumberToken initial_sequence_number;

  RunTestSequence(
      OpenLensOverlay(), SelectRegionInLensOverlay(kOverlayId, top_left_point),

      // Wait for the full-image text response to be received and text in the
      // selected region to be detected before issuing the copy accelerator.
      InAnyContext(WaitForStateChange(kOverlayId, detected_text_options_shown)),

      // Selecting a region should have opened the Contextual Tasks side panel.
      WaitForShow(kContextualTasksSidePanelWebViewElementId),

      // Focus the overlay, press CTRL+C, and ensure the detected text in the
      // selected region is saved to the clipboard.
      InAnyContext(
          FocusWebContents(kOverlayId), Do([&]() {
            ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
            clipboard->Clear(ui::ClipboardBuffer::kCopyPaste);
            initial_sequence_number =
                clipboard->GetSequenceNumber(ui::ClipboardBuffer::kCopyPaste);
          }),
          SendAccelerator(kOverlayId, ctrl_c_accelerator),
          PollState(
              kTextCopiedState,
              [&]() {
                return ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
                           ui::ClipboardBuffer::kCopyPaste) !=
                       initial_sequence_number;
              }),
          WaitForState(kTextCopiedState, true), Check([&]() {
            ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
            std::u16string clipboard_text = ui::clipboard_test_util::ReadText(
                clipboard, ui::ClipboardBuffer::kCopyPaste,
                /* data_dst = */ nullptr);
            return base::EqualsASCII(clipboard_text, "This is test text.");
          })));
}

// This tests the following CUJ:
//  (1) User navigates to a website.
//  (2) User opens lens overlay.
//  (3) User makes a selection that opens the Contextual Tasks side panel.
//  (4) User presses the escape key to close lens overlay.
IN_PROC_BROWSER_TEST_F(LensOverlayControllerCUJTest,
                       EscapeKeyCloseWithResultsPanel) {
  WaitForTemplateURLServiceToLoad();
  SidePanelUI::From(browser())->DisableAnimationsForTesting();
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);

  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  auto off_center_point = base::BindLambdaForTesting([browser_view]() {
    gfx::Point off_center =
        browser_view->GetContentsView()->GetBoundsInScreen().CenterPoint();
    off_center.Offset(50, 50);
    return off_center;
  });

  const ui::Accelerator escape_key(ui::VKEY_ESCAPE, ui::EF_NONE);

  RunTestSequence(
      OpenLensOverlay(),
      SelectRegionInLensOverlay(kOverlayId, off_center_point),

      // Selecting a region should have opened the Contextual Tasks side panel.
      WaitForShow(kContextualTasksSidePanelWebViewElementId),

      // Press the escape key and ensure the overlay closes.
      InAnyContext(FocusWebContents(kOverlayId),
                   SendAccelerator(kOverlayId, escape_key),
                   WaitForHide(kOverlayId)));
}

// This tests the following CUJ:
//  (1) User navigates to a website.
//  (2) User opens lens overlay.
//  (3) User drags to select a manual region on the overlay.
//  (4) The Contextual Tasks side panel opens.
IN_PROC_BROWSER_TEST_F(LensOverlayControllerCUJTest, SelectManualRegion) {
  WaitForTemplateURLServiceToLoad();
  SidePanelUI::From(browser())->DisableAnimationsForTesting();
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);

  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  auto off_center_point = base::BindLambdaForTesting([browser_view]() {
    gfx::Point off_center =
        browser_view->GetContentsView()->GetBoundsInScreen().CenterPoint();
    off_center.Offset(100, 100);
    return off_center;
  });

  RunTestSequence(
      OpenLensOverlay(),
      SelectRegionInLensOverlay(kOverlayId, off_center_point),

      // Selecting a region should have opened the Contextual Tasks side panel.
      WaitForShow(kContextualTasksSidePanelWebViewElementId));
}

// This tests the following CUJ:
//  (1) User navigates to a website.
//  (2) User right-clicks an image and opens lens overlay.
//  (3) The Contextual Tasks side panel opens.
// Disabled on mac because the mac interaction test
// util implementation does not support setting the input (mouse / keyboard)
// type for a context menu item selection.
#if BUILDFLAG(IS_MAC)
#define MAYBE_SearchForImage DISABLED_SearchForImage
#else
#define MAYBE_SearchForImage SearchForImage
#endif
IN_PROC_BROWSER_TEST_F(LensOverlayControllerCUJTest, MAYBE_SearchForImage) {
  WaitForTemplateURLServiceToLoad();
  SidePanelUI::From(browser())->DisableAnimationsForTesting();
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);

  RunTestSequence(
      OpenLensOverlayFromImage(),

      // The overlay controller is an independent floating widget
      // associated with a tab rather than a browser window, so by
      // convention gets its own element context.
      InAnyContext(
          InstrumentNonTabWebView(kOverlayId,
                                  LensOverlayController::kOverlayId),
          WaitForWebContentsReady(
              kOverlayId, GURL(chrome::kChromeUILensOverlayUntrustedURL))),

      // The Contextual Tasks side panel should open.
      WaitForShow(kContextualTasksSidePanelWebViewElementId));
}

// This tests the following CUJ:
//  (1) User navigates to a website.
//  (2) User right-clicks a video and opens "Search with Google Lens".
//  (3) The Contextual Tasks side panel opens.
// Disabled on mac because the mac interaction test
// util implementation does not support setting the input (mouse / keyboard)
// type for a context menu item selection.
#if BUILDFLAG(IS_MAC)
#define MAYBE_SearchForVideoFrame DISABLED_SearchForVideoFrame
#else
#define MAYBE_SearchForVideoFrame SearchForVideoFrame
#endif
IN_PROC_BROWSER_TEST_P(ParameterizedLensOverlayControllerCUJTest,
                       MAYBE_SearchForVideoFrame) {
  WaitForTemplateURLServiceToLoad();
  SidePanelUI::From(browser())->DisableAnimationsForTesting();
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);

  RunTestSequence(
      OpenLensOverlayFromVideo(),

      // The overlay controller is an independent floating widget
      // associated with a tab rather than a browser window, so by
      // convention gets its own element context.
      InAnyContext(
          InstrumentNonTabWebView(kOverlayId,
                                  LensOverlayController::kOverlayId),
          WaitForWebContentsReady(
              kOverlayId, GURL(chrome::kChromeUILensOverlayUntrustedURL))),

      // The Contextual Tasks side panel should open.
      WaitForShow(kContextualTasksSidePanelWebViewElementId));
}

// This tests the following CUJ:
//  (1) User navigates to a webpage.
//  (2) User opens lens overlay.
//  (3) The CSB should say "Ask about this page".
//  (4) User submits a query in the overlay searchbox, closing the overlay and
//      opening the Contextual Tasks side panel.
//  (5) The user navigates to a PDF and reopens the lens overlay.
//  (6) The CSB should say "Ask about this document".
IN_PROC_BROWSER_TEST_F(LensOverlayControllerCUJTest, NavigationsUpdateCSB) {
  WaitForTemplateURLServiceToLoad();
  SidePanelUI::From(browser())->DisableAnimationsForTesting();
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSecondOverlayId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kHintTextUpdatedEvent);

  const GURL pdf_url = embedded_test_server()->GetURL(kPdfDocument);

  // Paths to searchbox hint text.
  const DeepQuery kPathToOverlaySearchboxInput{
      "lens-overlay-app",
      "cr-lens-searchbox",
      "cr-searchbox-input",
      "input",
  };
  const DeepQuery kPathToOverlayGhostLoaderText{
      "lens-overlay-app", "cr-searchbox-ghost-loader", "#hint-text1"};

  // Helper function to check for specific text in an element.
  auto CheckSearchboxHintText = [](ui::ElementIdentifier web_contents_id,
                                   const DeepQuery& query,
                                   const std::string& expected_text) {
    return CheckJsResultAt(web_contents_id, query,
                           base::StringPrintf("el => el.placeholder === '%s'",
                                              expected_text.c_str()));
  };
  auto CheckGhostLoaderText = [](ui::ElementIdentifier web_contents_id,
                                 const DeepQuery& query,
                                 const std::string& expected_text) {
    return CheckJsResultAt(
        web_contents_id, query,
        base::StringPrintf("el => el.innerText.trim() === '%s'",
                           expected_text.c_str()));
  };

  // State change to wait for the hint text to update.
  StateChange hint_text_updated;
  hint_text_updated.event = kHintTextUpdatedEvent;
  hint_text_updated.type = StateChange::Type::kExistsAndConditionTrue;
  hint_text_updated.where = kPathToOverlaySearchboxInput;
  hint_text_updated.test_function =
      "el => el.placeholder === 'Ask about this document'";

  RunTestSequence(
      OpenLensOverlay(),

      // The overlay controller is an independent floating widget associated
      // with a tab rather than a browser window, so by convention gets its own
      // element context.
      InAnyContext(
          InstrumentNonTabWebView(kOverlayId,
                                  LensOverlayController::kOverlayId),
          WaitForWebContentsReady(
              kOverlayId, GURL(chrome::kChromeUILensOverlayUntrustedURL))),

      // The CSB should be in the overlay with the text "Ask about this page".
      InSameContext(
          WaitForShow(LensOverlayController::kOverlayId),
          WaitForScreenshotRendered(kOverlayId),
          CheckSearchboxHintText(kOverlayId, kPathToOverlaySearchboxInput,
                                 "Ask about this page"),
          CheckGhostLoaderText(kOverlayId, kPathToOverlayGhostLoaderText,
                               "Generating suggestions for this page…")),

      // Submit a query in the overlay searchbox.
      InSameContext(
          // Focus the overlay to receive input events.
          FocusWebContents(kOverlayId),

          // Focus the searchbox.
          ExecuteJsAt(kOverlayId, kPathToOverlaySearchboxInput,
                      "(el) => { el.focus(); }",
                      ExecuteJsMode::kWaitForCompletion),

          // Enter a query into the searchbox.
          ExecuteJsAt(
              kOverlayId, kPathToOverlaySearchboxInput,
              base::StringPrintf(
                  "(el) => { el.value = '%s'; el.dispatchEvent(new "
                  "Event('input', { bubbles: true })); el.dispatchEvent(new "
                  "Event('change', { bubbles: true }));}",
                  "test query"),
              ExecuteJsMode::kWaitForCompletion),

          // Simulate the enter key being pressed.
          ExecuteJsAt(
              kOverlayId, kPathToOverlaySearchboxInput,
              base::StringPrintf(
                  "(el) => { el.dispatchEvent(new KeyboardEvent('keydown', { "
                  "key:'%s', bubbles: true, cancelable: true, composed: true "
                  "}));}",
                  "Enter"),
              ExecuteJsMode::kFireAndForget)),

      // Screenshot is implicitly uploaded with CSB query, closing the overlay
      // and opening the Contextual Tasks side panel.
      FinishScreenshotUpload(), WaitForHide(kOverlayId),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),

      // The user navigates to a PDF and reopens the Lens overlay.
      InAnyContext(InstrumentTab(kActiveTab),
                   NavigateWebContents(kActiveTab, pdf_url),
                   WaitForWebContentsReady(kActiveTab, pdf_url),
                   EnsurePresent(kContextualTasksSidePanelWebViewElementId),
                   PressButton(kToolbarAppMenuButtonElementId),
                   WaitForShow(AppMenuModel::kShowLensOverlay),
                   ScrollIntoView(AppMenuModel::kShowLensOverlay),
                   SelectMenuItem(AppMenuModel::kShowLensOverlay)),

      InAnyContext(InstrumentNonTabWebView(kSecondOverlayId,
                                           LensOverlayController::kOverlayId),
                   WaitForWebContentsReady(
                       kSecondOverlayId,
                       GURL(chrome::kChromeUILensOverlayUntrustedURL))),

      // The CSB in the overlay should say "Ask about this document".
      InSameContext(
          WaitForShow(LensOverlayController::kOverlayId),
          WaitForScreenshotRendered(kSecondOverlayId),
          WaitForStateChange(kSecondOverlayId, hint_text_updated),
          CheckSearchboxHintText(kSecondOverlayId, kPathToOverlaySearchboxInput,
                                 "Ask about this document"),
          CheckGhostLoaderText(kSecondOverlayId, kPathToOverlayGhostLoaderText,
                               "Generating suggestions for this document…")));
}

class LensOverlayControllerPromoTest : public LensOverlayControllerCUJTest {
 public:
  LensOverlayControllerPromoTest()
      : LensOverlayControllerPromoTest(
            feature_engagement::kIPHSidePanelContextualTasksPinnableFeature) {}

  template <typename... Args>
  explicit LensOverlayControllerPromoTest(Args&&... args)
      : LensOverlayControllerCUJTest(std::forward<Args>(args)...) {}

  ~LensOverlayControllerPromoTest() override = default;

  void SetUpFeatureList() override {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{lens::features::kLensOverlay, {}},
         {media::kContextMenuSearchForVideoFrame, {}},
         {lens::features::kLensOverlayContextualSearchbox,
          {{"use-pdfs-as-context", "true"}, {"auto-focus-searchbox", "false"}}},
         {contextual_tasks::kContextualTasksPinningV2, {}},
         {contextual_tasks::kEnableContextualTasksPinButtonInToolbar, {}},
         {contextual_tasks::kContextualTasksForceEntryPointEligibility, {}}},
        /*disabled_features=*/{features::kNonBlockingOsClipboardReads});
  }

  MultiStep ShowAndAcceptPinnablePromo() {
    return Steps(
        // Show the pinnable Contextual Tasks IPH promo anchored to the
        // ephemeral toolbar button.
        MaybeShowPromo(
            feature_engagement::kIPHSidePanelContextualTasksPinnableFeature),

        // Pin the side panel via the promo's action button. This dismisses the
        // IPH, pins the toolbar button, and launches the follow-up tutorial
        // help bubble showing where the item was pinned.
        PressButton(user_education::HelpBubbleView::kDefaultButtonIdForTesting),

        // Specifying transition-only-on-event here means even if there is a
        // different help bubble already in-frame, this step will succeed when
        // any help bubble goes away. Must immediately follow `PressButton` so
        // the synchronous bubble-close event transitions this step rather than
        // waiting for the newly opened tutorial bubble to close.
        WaitForHide(
            user_education::HelpBubbleView::kHelpBubbleElementIdForTesting)
            .SetTransitionOnlyOnEvent(true),

        WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
        WaitForShow(
            user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
        CheckResult(
            [this]() {
              return PinnedToolbarActionsModel::Get(browser()->GetProfile())
                  ->Contains(kActionSidePanelShowContextualTasks);
            },
            true));
  }
};

IN_PROC_BROWSER_TEST_F(LensOverlayControllerPromoTest, ShowsPromo) {
  // Use the same setup and initial sequence as `SelectManualRegion` above in
  // order to trigger the side panel.

  WaitForTemplateURLServiceToLoad();
  SidePanelUI::From(browser())->DisableAnimationsForTesting();
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);

  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());

  auto off_center_point = base::BindLambdaForTesting([browser_view]() {
    gfx::Point off_center =
        browser_view->GetContentsView()->GetBoundsInScreen().CenterPoint();
    off_center.Offset(100, 100);
    return off_center;
  });

  RunTestSequence(
      OpenLensOverlay(),
      SelectRegionInLensOverlay(kOverlayId, off_center_point),

      // Selecting a region should have opened the Contextual Tasks side panel
      // and shown the ephemeral toolbar button.
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      ShowAndAcceptPinnablePromo());
}

class LensOverlayControllerPromoOverflowTest
    : public LensOverlayControllerPromoTest {
 public:
  LensOverlayControllerPromoOverflowTest()
      : LensOverlayControllerPromoTest(
            feature_engagement::kIPHSidePanelContextualTasksPinnableFeature,
            feature_engagement::
                kIPHContextualTasksEphemeralToolbarButtonFeature) {
    // Must be called before the browser is created so Views' ToolbarController
    // also allows toolbar buttons to overflow.
    ToolbarControllerUtil::SetPreventOverflowForTesting(false);
  }
  ~LensOverlayControllerPromoOverflowTest() override {
    ToolbarControllerUtil::SetPreventOverflowForTesting(true);
  }

  MultiStep OverflowToolbar() {
    return Steps(
        // Wait for the popped-out toolbar action's fade-in animation to finish
        // before adding dummy buttons. While `AnimatingLayoutManager` is still
        // animating from 0 width, `GetMinimumSize()` reports 0 so `ToolbarView`
        // hides the entire `PinnedToolbarActionsContainer` when squeezing the
        // toolbar into overflow.
        Do([this]() { PinnedActionTestAccessor::WaitForAnimation(browser()); }),
        CheckView(
            kBrowserViewElementId,
            [](BrowserView* browser_view) {
              ToolbarView* const container_view = browser_view->toolbar();
              const ToolbarController* const controller =
                  container_view->toolbar_controller();
              constexpr gfx::Size kButtonSize{16, 16};
              int added_buttons = 0;
              // Stop immediately if opening the side panel already narrowed the
              // WebUI toolbar into overflow (which occurs below preferred
              // width, before `container_view` is squeezed past its minimum
              // width as checked by `IsOverflowedForTesting`).
              while (!BrowserElements::From(browser_view->browser())
                          ->GetElement(kToolbarOverflowButtonElementId) &&
                     !ToolbarNotCollapsedPrecondition::IsOverflowedForTesting(
                         controller, container_view)) {
                if (++added_buttons >= 200) {
                  return false;
                }
                auto* const button = container_view->AddChildView(
                    std::make_unique<ToolbarButton>());
                button->SetPreferredSize(kButtonSize);
                button->SetMinSize(kButtonSize);
                button->GetViewAccessibility().SetName(u"dummy");
                button->SetVisible(true);
                views::test::RunScheduledLayout(browser_view);
              }
              return true;
            }),
        WaitForShow(kToolbarOverflowButtonElementId));
  }
};

// Verifies that the Contextual Tasks pinning promo still shows when the toolbar
// is in overflow mode (since the open side panel keeps its anchor
// unoverflowed), while non-exempt promos on the same anchor are blocked with
// `kWindowTooSmall`.
IN_PROC_BROWSER_TEST_F(LensOverlayControllerPromoOverflowTest,
                       ShowsPromoWhenToolbarCollapsed) {
  WaitForTemplateURLServiceToLoad();
  SidePanelUI::From(browser())->DisableAnimationsForTesting();
  PinnedActionTestAccessor::ReduceAnimationDuration(browser());
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);

  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  auto off_center_point = base::BindLambdaForTesting([browser_view]() {
    gfx::Point off_center =
        browser_view->GetContentsView()->GetBoundsInScreen().CenterPoint();
    off_center.Offset(100, 100);
    return off_center;
  });

  RunTestSequence(
      OpenLensOverlay(),
      SelectRegionInLensOverlay(kOverlayId, off_center_point),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      OverflowToolbar(),
      // Verify directly that the toolbar is overflowed while the Contextual
      // Tasks button itself stays unoverflowed (in WebUI, overflowed pinned
      // actions are re-tracked at the overflow button's bounds and
      // `WebUIPinnedToolbarActions::IsOverflowed()` is not implemented).
      CheckResult(
          [this]() {
            if (!features::IsWebUIPinnedToolbarActionsEnabled() &&
                ToolbarButtonProvider::From(browser())
                    ->GetPinnedToolbarActions()
                    ->IsOverflowed(kActionSidePanelShowContextualTasks)) {
              return false;
            }
            auto* const elements = BrowserElements::From(browser());
            const ui::TrackedElement* const action = elements->GetElement(
                kPinnedToolbarActionShowSidePanelContextualTasksElementId);
            const ui::TrackedElement* const overflow =
                elements->GetElement(kToolbarOverflowButtonElementId);
            return action && overflow &&
                   action->GetScreenBounds() != overflow->GetScreenBounds();
          },
          true),
      // Non-exempt promos on the same anchor are still blocked by toolbar
      // overflow.
      MaybeShowPromo(
          feature_engagement::kIPHContextualTasksEphemeralToolbarButtonFeature,
          user_education::FeaturePromoResult::kWindowTooSmall),
      ShowAndAcceptPinnablePromo());
}

class LensPreselectionBubbleInteractiveUiTest
    : public LensOverlayControllerCUJTest {
 public:
  LensPreselectionBubbleInteractiveUiTest() = default;
  ~LensPreselectionBubbleInteractiveUiTest() override = default;
  LensPreselectionBubbleInteractiveUiTest(
      const LensPreselectionBubbleInteractiveUiTest&) = delete;
  void operator=(const LensPreselectionBubbleInteractiveUiTest&) = delete;

  auto SetConnectionOffline() {
    return Do(base::BindLambdaForTesting([&]() {
      // Set the network connection type to being offline.
      scoped_mock_network_change_notifier =
          std::make_unique<net::test::ScopedMockNetworkChangeNotifier>();
      scoped_mock_network_change_notifier->mock_network_change_notifier()
          ->SetConnectionType(net::NetworkChangeNotifier::CONNECTION_NONE);
    }));
  }

  void TearDownOnMainThread() override {
    scoped_mock_network_change_notifier.reset();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  raw_ptr<views::Widget> preselection_widget_;
  std::unique_ptr<net::test::ScopedMockNetworkChangeNotifier>
      scoped_mock_network_change_notifier;
};

// This tests the following CUJ:
//  (1) User opens the Lens Overlay while offline..
//  (2) The user presses the exit button in the preselection bubble.
//  (3) The overlay should close.
IN_PROC_BROWSER_TEST_F(LensPreselectionBubbleInteractiveUiTest,
                       PermissionBubbleOffline) {
  RunTestSequence(
      EnsureNotPresent(lens::LensPreselectionBubble::kExitButtonElementId),
      SetConnectionOffline(), OpenLensOverlay(),
      WaitForShow(lens::LensPreselectionBubble::kExitButtonElementId),
      PressButton(lens::LensPreselectionBubble::kExitButtonElementId),
      WaitForHide(LensOverlayController::kOverlayId));
}

// Runs with the contextual searchbox disabled so that the omnibox, rather than
// the overlay searchbox, is what takes focus.
class LensPreselectionBubbleOmniboxFocusInteractiveUiTest
    : public LensOverlayInteractiveTestBase {
 public:
  LensPreselectionBubbleOmniboxFocusInteractiveUiTest() = default;
  ~LensPreselectionBubbleOmniboxFocusInteractiveUiTest() override = default;

  void SetUpFeatureList() override {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{lens::features::kLensOverlay},
        /*disabled_features=*/{
            lens::features::kLensOverlayContextualSearchbox,
            lens::features::kLensOverlayNonBlockingPrivacyNotice,
            features::kNonBlockingOsClipboardReads});
  }

  auto FocusLocationBar() {
    return Do([this]() {
      BrowserWindow::FromBrowser(browser())->GetLocationBar()->FocusLocation(
          /*is_user_initiated=*/false, /*clear_focus_if_failed=*/false);
    });
  }

  auto FocusOverlayWebView() {
    return WithElement(LensOverlayController::kOverlayId,
                       [this](ui::TrackedElement* el) {
                         AsView<views::WebView>(el)->RequestFocus();
                       });
  }
};

// This tests the following CUJ:
//  (1) User opens the Lens Overlay; the preselection toast is shown.
//  (2) Focus moves to the omnibox; the toast is hidden.
//  (3) Focus moves back to the overlay; the toast is shown again.
//
// This depends on the browser window being active, since views only grants
// focus (and hence the omnibox only reports a focus change) on an active
// widget, so it must run as an interactive UI test.
IN_PROC_BROWSER_TEST_F(LensPreselectionBubbleOmniboxFocusInteractiveUiTest,
                       PreselectionToastOmniboxFocusState) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);

  // With WebUILocationBar enabled, the toolbar WebUI initializes
  // asynchronously; make sure it is ready before changing omnibox focus.
  WaitForInitialWebUIToolbar(browser());

  RunTestSequence(
      EnsureNotPresent(kLensPreselectionBubbleElementId), OpenLensOverlay(),
      InAnyContext(
          InstrumentNonTabWebView(kOverlayId,
                                  LensOverlayController::kOverlayId),
          WaitForWebContentsReady(
              kOverlayId, GURL(chrome::kChromeUILensOverlayUntrustedURL))),
      InSameContext(WaitForShow(LensOverlayController::kOverlayId),
                    WaitForScreenshotRendered(kOverlayId)),
      // The toast is visible while the overlay is showing.
      InAnyContext(WaitForShow(kLensPreselectionBubbleElementId)),
      // The toast is hidden while the omnibox has focus.
      FocusLocationBar(),
      InAnyContext(WaitForHide(kLensPreselectionBubbleElementId)),
      // The toast is shown again once focus returns to the overlay.
      FocusOverlayWebView(),
      InAnyContext(WaitForShow(kLensPreselectionBubbleElementId)));
}

using LensOverlayControllerReturnToPageCUJTest = LensOverlayControllerCUJTest;

// This tests the following CUJ:
//  (1) User navigates to a website.
//  (2) User opens lens overlay and selects a region, opening the Contextual
//      Tasks side panel.
//  (3) User navigates to a new page in the same tab.
//  (4) The overlay should close, while the Contextual Tasks side panel remains
//      open.
IN_PROC_BROWSER_TEST_F(LensOverlayControllerReturnToPageCUJTest,
                       HidesOverlayOnClobberTab) {
  WaitForTemplateURLServiceToLoad();
  SidePanelUI::From(browser())->DisableAnimationsForTesting();
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);

  const GURL second_url = embedded_test_server()->GetURL(kDocumentWithVideo);
  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());

  auto off_center_point = base::BindLambdaForTesting([browser_view]() {
    gfx::Point off_center =
        browser_view->GetContentsView()->GetBoundsInScreen().CenterPoint();
    off_center.Offset(100, 100);
    return off_center;
  });

  RunTestSequence(
      // Open lens overlay and select a region.
      OpenLensOverlay(),
      SelectRegionInLensOverlay(kOverlayId, off_center_point),

      // Selecting a region should have opened the Contextual Tasks side panel.
      WaitForShow(kContextualTasksSidePanelWebViewElementId),

      // Navigate to another page in the same tab.
      InAnyContext(InstrumentTab(kActiveTab),
                   NavigateWebContents(kActiveTab, second_url)),

      // Ensure the overlay is hidden while the Contextual Tasks side panel
      // remains visible.
      WaitForHide(kOverlayId), EnsureNotPresent(kOverlayId),
      EnsurePresent(kContextualTasksSidePanelWebViewElementId));
}

// This tests the following CUJ:
//  (1) User navigates to a website.
//  (2) User opens lens overlay.
//  (3) User selects a region and the Contextual Tasks side panel opens.
//  (4) User clicks the close button.
//  (5) The overlay should close, while the Contextual Tasks side panel remains
//      open.
IN_PROC_BROWSER_TEST_F(LensOverlayControllerReturnToPageCUJTest,
                       CloseButtonHidesOnlyOverlay) {
  WaitForTemplateURLServiceToLoad();
  SidePanelUI::From(browser())->DisableAnimationsForTesting();
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);

  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());

  // In the lens overlay.
  const DeepQuery kPathToCloseButton{
      "lens-overlay-app",
      "lens-selection-overlay",
      "#closeButton",
  };
  constexpr char kClickFn[] = "(el) => { el.click(); }";

  auto off_center_point = base::BindLambdaForTesting([browser_view]() {
    gfx::Point off_center =
        browser_view->GetContentsView()->GetBoundsInScreen().CenterPoint();
    off_center.Offset(100, 100);
    return off_center;
  });

  RunTestSequence(
      OpenLensOverlay(),
      SelectRegionInLensOverlay(kOverlayId, off_center_point),

      // Selecting a region should have opened the Contextual Tasks side panel.
      WaitForShow(kContextualTasksSidePanelWebViewElementId),

      // Click the overlay close button and wait for the overlay to hide.
      InAnyContext(EnsurePresent(kOverlayId, kPathToCloseButton),
                   ExecuteJsAt(kOverlayId, kPathToCloseButton, kClickFn,
                               ExecuteJsMode::kFireAndForget),
                   WaitForHide(kOverlayId)),

      // Ensure the Contextual Tasks side panel remains visible.
      EnsurePresent(kContextualTasksSidePanelWebViewElementId));
}

// This tests the following CUJ:
//  (1) User navigates to a website.
//  (2) User opens lens overlay.
//  (3) User selects a region and the Contextual Tasks side panel opens.
//  (4) User opens a new tab.
//  (5) The overlay and Contextual Tasks side panel should hide.
//  (6) User switches back to the original tab.
//  (7) The overlay and Contextual Tasks side panel should reshow.
IN_PROC_BROWSER_TEST_F(LensOverlayControllerReturnToPageCUJTest,
                       OverlayReshowsWhenTabIsSwitchedBackToForeground) {
  WaitForTemplateURLServiceToLoad();
  SidePanelUI::From(browser())->DisableAnimationsForTesting();
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);

  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  auto off_center_point = base::BindLambdaForTesting([browser_view]() {
    gfx::Point off_center =
        browser_view->GetContentsView()->GetBoundsInScreen().CenterPoint();
    off_center.Offset(100, 100);
    return off_center;
  });

  RunTestSequence(
      OpenLensOverlay(),
      SelectRegionInLensOverlay(kOverlayId, off_center_point),

      // Selecting a region should have opened the Contextual Tasks side panel.
      WaitForShow(kContextualTasksSidePanelWebViewElementId),

      // Open a new tab to background the original tab.
      OpenArbitraryNewTab(),

      // Ensure the overlay and Contextual Tasks side panel are hidden.
      EnsureNotPresent(LensOverlayController::kOverlayId),
      EnsureNotPresent(kContextualTasksSidePanelWebViewElementId),

      // Switch back to the original tab.
      SelectTab(kTabStripElementId, 0),

      // Ensure the overlay and Contextual Tasks side panel reshow.
      WaitForShow(LensOverlayController::kOverlayId),
      WaitForShow(kContextualTasksSidePanelWebViewElementId));
}

class LensOverlayControllerEduActionChipTest
    : public LensOverlayControllerCUJTest {
 public:
  LensOverlayControllerEduActionChipTest() = default;
  ~LensOverlayControllerEduActionChipTest() override = default;
  LensOverlayControllerEduActionChipTest(
      const LensOverlayControllerEduActionChipTest&) = delete;
  void operator=(const LensOverlayControllerEduActionChipTest&) = delete;

  void SetUpFeatureList() override {
    feature_list_.InitWithFeaturesAndParameters(
        {base::test::FeatureRefAndParams(
            lens::features::kLensOverlayEduActionChip,
            {{"max-shown-count", "5"}})},
        {features::kNonBlockingOsClipboardReads});
  }

  void SetupOptimizationFilter() {
    auto* optimization_guide_decider =
        OptimizationGuideKeyedServiceFactory::GetForProfile(
            browser()->GetProfile());
    // Simulate the URL being allowed by both the allowlist and the blocklist.
    optimization_guide_decider->AddHintWithMultipleOptimizationsForTesting(
        GURL(embedded_test_server()->GetURL(kDocumentWithNamedElement)),
        {optimization_guide::proto::LENS_OVERLAY_EDU_ACTION_CHIP_ALLOWLIST,
         optimization_guide::proto::LENS_OVERLAY_EDU_ACTION_CHIP_BLOCKLIST});
  }
};

// This tests the following CUJ:
//  (1) User navigates to a website that triggers the homework action chip.
//  (2) User clicks the action chip and the overlay opens. The chip should hide.
//  (3) User opens a new tab, then switches back. The chip should remain hidden.
//  (4) User closes the overlay.
//  (5) The chip should reshow.
IN_PROC_BROWSER_TEST_F(LensOverlayControllerEduActionChipTest,
                       HomeworkActionChipHidesWhenOverlayOpen) {
  SetupOptimizationFilter();
  WaitForTemplateURLServiceToLoad();
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);

  // In kDocumentWithNamedElement.
  const DeepQuery kPathToBody{
      "body",
  };

  // In the lens overlay.
  const DeepQuery kPathToCloseButton{
      "lens-overlay-app",
      "#closeButton",
  };
  constexpr char kClickFn[] = "(el) => { el.click(); }";

  const GURL url = embedded_test_server()->GetURL(kDocumentWithNamedElement);
  // Navigate to a matching page.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL(url)));
  // We need to wait for paint in order to take a screenshot of the page.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return browser()
        ->GetTabStripModel()
        ->GetActiveTab()
        ->GetContents()
        ->CompletedFirstVisuallyNonEmptyPaint();
  }));
  ASSERT_TRUE(TriggerLenOverlayHomeworkPageAction());

  RunTestSequence(
      // Ensure homework chip is visible.
      WaitForShow(kLensOverlayHomeworkPageActionIconElementId),

      PressButton(kLensOverlayHomeworkPageActionIconElementId),

      // The overlay controller is an independent floating widget associated
      // with a tab rather than a browser window, so by convention gets its own
      // element context.
      InAnyContext(
          InstrumentNonTabWebView(kOverlayId,
                                  LensOverlayController::kOverlayId),
          WaitForWebContentsReady(
              kOverlayId, GURL(chrome::kChromeUILensOverlayUntrustedURL))),

      // Ensure homework chip is not visible after the overlay opens.
      WaitForHide(kLensOverlayHomeworkPageActionIconElementId),

      OpenArbitraryNewTab(),

      // Switch back to the original tab.
      SelectTab(kTabStripElementId, 0),

      // Ensure homework chip is still not visible.
      EnsureNotPresent(kLensOverlayHomeworkPageActionIconElementId),

      InSameContext(EnsurePresent(kOverlayId, kPathToCloseButton),
                    ExecuteJsAt(kOverlayId, kPathToCloseButton, kClickFn,
                                ExecuteJsMode::kFireAndForget),
                    WaitForHide(kOverlayId)),

      // Ensure homework chip is visible again.
      WaitForShow(kLensOverlayHomeworkPageActionIconElementId));
}

class LensOverlayControllerCsbTest : public LensOverlayControllerCUJTest {
 public:
  LensOverlayControllerCsbTest() = default;
  ~LensOverlayControllerCsbTest() override = default;
};

IN_PROC_BROWSER_TEST_F(LensOverlayControllerCsbTest, ShowsCsbWhenEnabled) {
  WaitForTemplateURLServiceToLoad();
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);

  const DeepQuery kPathToOverlaySearchboxInput{
      "lens-overlay-app",
      "cr-lens-searchbox",
      "cr-searchbox-input",
      "input",
  };

  RunTestSequence(
      OpenLensOverlayProgrammatically(/*should_show_csb=*/true),
      InAnyContext(
          InstrumentNonTabWebView(kOverlayId,
                                  LensOverlayController::kOverlayId),
          WaitForWebContentsReady(
              kOverlayId, GURL(chrome::kChromeUILensOverlayUntrustedURL))),
      InSameContext(WaitForShow(LensOverlayController::kOverlayId),
                    WaitForScreenshotRendered(kOverlayId),
                    EnsurePresent(kOverlayId, kPathToOverlaySearchboxInput)));
}

IN_PROC_BROWSER_TEST_F(LensOverlayControllerCsbTest, HidesCsbWhenDisabled) {
  WaitForTemplateURLServiceToLoad();
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);

  const DeepQuery kPathToOverlaySearchboxInput{
      "lens-overlay-app",
      "cr-lens-searchbox",
      "cr-searchbox-input",
      "input",
  };

  RunTestSequence(
      OpenLensOverlayProgrammatically(/*should_show_csb=*/false),
      InAnyContext(
          InstrumentNonTabWebView(kOverlayId,
                                  LensOverlayController::kOverlayId),
          WaitForWebContentsReady(
              kOverlayId, GURL(chrome::kChromeUILensOverlayUntrustedURL))),
      InSameContext(
          WaitForShow(LensOverlayController::kOverlayId),
          WaitForScreenshotRendered(kOverlayId),
          CheckJsResultAt(kOverlayId, kPathToOverlaySearchboxInput,
                          "(el) => el.offsetParent === null || "
                          "el.getBoundingClientRect().width === 0 || "
                          "el.getBoundingClientRect().height === 0")));
}

class LensOverlayControllerHideCsbFlagTest
    : public LensOverlayControllerCUJTest {
 public:
  LensOverlayControllerHideCsbFlagTest() = default;
  ~LensOverlayControllerHideCsbFlagTest() override = default;

  void SetUpFeatureList() override {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{lens::features::kLensOverlay, {}},
         {media::kContextMenuSearchForVideoFrame, {}},
         {lens::features::kLensOverlayContextualSearchbox,
          {{"use-pdfs-as-context", "true"}, {"auto-focus-searchbox", "false"}}},
         {lens::features::kLensOverlayHideContextualSearchbox, {}}},
        /*disabled_features=*/{features::kNonBlockingOsClipboardReads});
  }
};

IN_PROC_BROWSER_TEST_F(LensOverlayControllerHideCsbFlagTest,
                       HidesCsbWhenHideFlagEnabled) {
  WaitForTemplateURLServiceToLoad();
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);

  const DeepQuery kPathToOverlaySearchboxInput{
      "lens-overlay-app",
      "cr-lens-searchbox",
      "cr-searchbox-input",
      "input",
  };
  const DeepQuery kPathToMoreOptionsButton{
      "lens-overlay-app",
      "#moreOptionsButton",
  };

  RunTestSequence(
      OpenLensOverlayProgrammatically(/*should_show_csb=*/true),
      InAnyContext(
          InstrumentNonTabWebView(kOverlayId,
                                  LensOverlayController::kOverlayId),
          WaitForWebContentsReady(
              kOverlayId, GURL(chrome::kChromeUILensOverlayUntrustedURL))),
      InSameContext(WaitForShow(LensOverlayController::kOverlayId),
                    WaitForScreenshotRendered(kOverlayId),
                    CheckJsResultAt(kOverlayId, kPathToOverlaySearchboxInput,
                                    "(el) => el.offsetParent === null || "
                                    "el.getBoundingClientRect().width === 0 || "
                                    "el.getBoundingClientRect().height === 0"),
                    CheckJsResultAt(kOverlayId, kPathToMoreOptionsButton,
                                    "(el) => el.offsetParent !== null")));
}

INSTANTIATE_TEST_SUITE_P(All,
                         ParameterizedLensOverlayControllerCUJTest,
                         testing::Bool());

}  // namespace
