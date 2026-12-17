// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/selection/selection_overlay_untrusted_ui.h"

#include "base/feature_list.h"
#include "build/branding_buildflags.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/resources/grit/glic_browser_resources.h"
#include "chrome/browser/glic/selection/selection_overlay_controller.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/lens/lens_overlay_colors.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/glic_untrusted_resources.h"
#include "chrome/grit/glic_untrusted_resources_map.h"
#include "chrome/grit/lens_untrusted_resources_map.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/native_theme/native_theme.h"
#include "ui/webui/resources/grit/webui_resources.h"
#include "ui/webui/webui_util.h"
#include "url/gurl.h"

namespace glic {

bool SelectionOverlayUntrustedUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  return GlicEnabling::IsProfileEligible(
      Profile::FromBrowserContext(browser_context));
}

SelectionOverlayUntrustedUI::SelectionOverlayUntrustedUI(content::WebUI* web_ui)
    : UntrustedTopChromeWebUIController(web_ui) {
  // Set up the chrome-untrusted://glic/selection-overlay source.
  content::WebUIDataSource* html_source =
      content::WebUIDataSource::CreateAndAdd(
          web_ui->GetWebContents()->GetBrowserContext(),
          chrome::kChromeUIGlicUntrustedURL);
  CHECK(html_source);
  webui::SetupWebUIDataSource(html_source, kGlicUntrustedResources,
                              IDR_GLIC_UNTRUSTED_SELECTION_OVERLAY_HTML);
  static constexpr webui::LocalizedString kLocalizedStrings[] = {
      {"searchScreenshot",
       IDS_LENS_OVERLAY_SEARCH_SCREENSHOT_ACCESSIBILITY_LABEL},
      {"topLeftSliderAriaLabel",
       IDS_LENS_OVERLAY_TOP_LEFT_CORNER_SLIDER_ACCESSIBILITY_LABEL},
      {"topRightSliderAriaLabel",
       IDS_LENS_OVERLAY_TOP_RIGHT_CORNER_SLIDER_ACCESSIBILITY_LABEL},
      {"bottomRightSliderAriaLabel",
       IDS_LENS_OVERLAY_BOTTOM_RIGHT_CORNER_SLIDER_ACCESSIBILITY_LABEL},
      {"bottomLeftSliderAriaLabel",
       IDS_LENS_OVERLAY_BOTTOM_LEFT_CORNER_SLIDER_ACCESSIBILITY_LABEL},
      {"close", IDS_CLOSE},
      {"settings", IDS_SETTINGS_SETTINGS},
      {"sendFeedback", IDS_LENS_SEND_FEEDBACK},
      {"askGemini", IDS_GLIC_BUTTON_ENTRYPOINT_ASK_GEMINI_LABEL},
      {"askGeminiMore", IDS_GLIC_SELECTION_ASK_GEMINI_MORE},
      {"switchProviderTooltip", IDS_GLIC_SELECTION_SWITCH_PROVIDER_TOOLTIP},
      {"submitPrompt", IDS_GLIC_SELECTION_SUBMIT_PROMPT},
      {"startVoiceInput", IDS_GLIC_SELECTION_START_VOICE_INPUT},
      {"stopVoiceInput", IDS_GLIC_SELECTION_STOP_VOICE_INPUT},
      {"voiceInputListening", IDS_GLIC_SELECTION_VOICE_INPUT_LISTENING},
      {"fetchingPageContent", IDS_GLIC_SELECTION_FETCHING_PAGE_CONTENT},
      {"sharingDisclaimer", IDS_GLIC_SELECTION_SHARING_DISCLAIMER},
      {"errorNotice", IDS_GLIC_ERROR_NOTICE},
  };
  html_source->AddLocalizedStrings(kLocalizedStrings);
  html_source->AddBoolean("enableShimmer", true);
  html_source->AddBoolean("enableBorderGlow", true);
  html_source->AddBoolean("enableKeyboardSelection", false);
  html_source->AddInteger("tapRegionHeight", 300);
  html_source->AddInteger("tapRegionWidth", 300);
  html_source->AddBoolean("enableGradientRegionStroke", false);
  const auto* web_theme = ui::NativeTheme::GetInstanceForWeb();
  html_source->AddInteger(
      "pageScrollbarWidth",
      web_theme->use_overlay_scrollbar()
          ? 0
          : web_theme
                ->GetPartSize(ui::NativeTheme::kScrollbarVerticalTrack,
                              ui::NativeTheme::kNormal, {})
                .width());
  html_source->AddBoolean("enableWhiteRegionStroke", true);
  html_source->AddInteger("lineSelectionStrokeWidth", 40);
  html_source->AddInteger("colorLineSelectionGradient1",
                          lens::kColorLineSelectionGradient1);
  html_source->AddInteger("colorLineSelectionGradient2",
                          lens::kColorLineSelectionGradient2);
  html_source->AddInteger("colorLineSelectionGradient3",
                          lens::kColorLineSelectionGradient3);
  html_source->AddBoolean("enableRegionSelectedGlow", true);
  html_source->AddInteger("sliderChangedTimeout", 1000);
  html_source->AddBoolean("cornerSlidersEnabled", true);
  html_source->AddBoolean("enableShimmerSparkles", true);
  html_source->AddInteger("colorFallbackPrimary", lens::kColorFallbackPrimary);
  html_source->AddInteger("colorFallbackShaderLayer1",
                          lens::kColorFallbackShaderLayer1);
  html_source->AddInteger("colorFallbackShaderLayer2",
                          lens::kColorFallbackShaderLayer2);
  html_source->AddInteger("colorFallbackShaderLayer3",
                          lens::kColorFallbackShaderLayer3);
  html_source->AddInteger("colorFallbackShaderLayer4",
                          lens::kColorFallbackShaderLayer4);
  html_source->AddInteger("colorFallbackShaderLayer5",
                          lens::kColorFallbackShaderLayer5);
  html_source->AddInteger("colorFallbackScrim", lens::kColorFallbackScrim);
  html_source->AddInteger("colorFallbackSurfaceContainerHighestLight",
                          lens::kColorFallbackSurfaceContainerHighestLight);
  html_source->AddInteger("colorFallbackSurfaceContainerHighestDark",
                          lens::kColorFallbackSurfaceContainerHighestDark);
  html_source->AddInteger("colorFallbackSelectionElement",
                          lens::kColorFallbackSelectionElement);
  html_source->AddBoolean("enableMultiRegionSelection", true);
  html_source->AddResourcePath("glic_region_selection_cursor_icon.svg",
                               IDR_GLIC_REGION_SELECTION_CURSOR_ICON);
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  html_source->AddResourcePath("google_search.svg",
                               IDR_SEARCHBOX_ICONS_GOOGLE_G_SVG);
#else
  html_source->AddResourcePath("google_search.svg",
                               IDR_SEARCHBOX_ICONS_SEARCH_CR23_SVG);
#endif
  html_source->AddBoolean(
      "lineSelection",
      base::FeatureList::IsEnabled(features::kGlicRegionSelectionLine));
  html_source->AddBoolean(
      "lineSelectionForTouch",
      base::FeatureList::IsEnabled(features::kGlicRegionSelectionLineForTouch));
  html_source->AddBoolean(
      "enableSelectionOverlayPrompt",
      base::FeatureList::IsEnabled(features::kGlicSelectionOverlayPrompt));
  html_source->AddBoolean(
      "enableSelectionOverlayPromptBox",
      base::FeatureList::IsEnabled(features::kGlicSelectionOverlayPromptBox));
  const GURL dogfood_feedback_url(
      features::kGlicSelectionOverlayDogfoodFeedbackUrl.Get());
  html_source->AddBoolean("enableSelectionOverlayDogfoodFeedback",
                          base::FeatureList::IsEnabled(
                              features::kGlicSelectionOverlayDogfoodFeedback) &&
                              dogfood_feedback_url.is_valid() &&
                              dogfood_feedback_url.SchemeIsHTTPOrHTTPS());

  // TODO(b/489801993): Refactor shared resources into a common directory to
  // avoid manual path concatenation for Lens and the Glic selection overlay.
  for (const auto& resource : kLensUntrustedResources) {
    html_source->AddResourcePath(base::StrCat({"lens/", resource.path}),
                                 resource.id);

    std::string_view path(resource.path);
    if (path.contains(".svg") ||
        path.contains("post_selection_paint_worklet.js")) {
      html_source->AddResourcePath(
          base::StrCat({"selection-overlay/", resource.path}), resource.id);
    }
  }
}

SelectionOverlayUntrustedUI::~SelectionOverlayUntrustedUI() = default;

void SelectionOverlayUntrustedUI::BindInterface(
    mojo::PendingReceiver<selection::SelectionOverlayPageHandlerFactory>
        receiver) {
  selection_page_factory_receiver_.reset();
  selection_page_factory_receiver_.Bind(std::move(receiver));
}

SelectionOverlayController&
SelectionOverlayUntrustedUI::GetSelectionOverlayController() {
  SelectionOverlayController* controller =
      SelectionOverlayController::FromOverlayWebContents(
          web_ui()->GetWebContents());
  return *controller;
}

void SelectionOverlayUntrustedUI::CreatePageHandler(
    mojo::PendingReceiver<selection::SelectionOverlayPageHandler> receiver,
    mojo::PendingRemote<selection::SelectionOverlayPage> page) {
  if (page_handler_requested_) {
    selection_page_factory_receiver_.ReportBadMessage(
        "CreatePageHandler called more than once");
    return;
  }
  page_handler_requested_ = true;
  SelectionOverlayController& controller = GetSelectionOverlayController();
  content::WebContents* contents = web_ui()->GetWebContents();
  if (controller.CanBindOverlay(contents)) {
    controller.BindOverlay(std::move(receiver), std::move(page));
    return;
  }
  // Only a prewarmed overlay may wait. The controller binds it once a session
  // adopts it; otherwise the endpoints are dropped with this WebUI.
  if (!controller.IsPrewarmedOverlay(contents)) {
    selection_page_factory_receiver_.ReportBadMessage(
        "CreatePageHandler called when the overlay cannot bind");
    return;
  }
  pending_handler_receiver_ = std::move(receiver);
  // Apply the expected session's interaction options right away, as a
  // session does on bind, so the page doesn't render (and animate) its
  // default state while it waits.
  mojo::Remote<selection::SelectionOverlayPage> page_remote(std::move(page));
  if (auto options = controller.GetPrewarmInteractionOptions()) {
    page_remote->SetInteractionOptions(std::move(options));
  }
  pending_page_ = page_remote.Unbind();
}

bool SelectionOverlayUntrustedUI::BindPendingPageHandler() {
  if (!pending_handler_receiver_.is_valid()) {
    return false;
  }
  SelectionOverlayController& controller = GetSelectionOverlayController();
  CHECK(controller.CanBindOverlay(web_ui()->GetWebContents()));
  controller.BindOverlay(std::move(pending_handler_receiver_),
                         std::move(pending_page_));
  return true;
}

WEB_UI_CONTROLLER_TYPE_IMPL(SelectionOverlayUntrustedUI)

}  // namespace glic
