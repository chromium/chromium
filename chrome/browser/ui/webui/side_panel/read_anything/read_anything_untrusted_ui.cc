// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/side_panel/read_anything/read_anything_untrusted_ui.h"

#include <string>
#include <utility>

#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/feedback/show_feedback_page.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/accelerator_table.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/webui/side_panel/read_anything/read_anything_untrusted_page_handler.h"
#include "chrome/browser/ui/webui/theme_source.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/side_panel_read_anything_resources.h"
#include "chrome/grit/side_panel_read_anything_resources_map.h"
#include "chrome/grit/side_panel_shared_resources_map.h"
#include "services/network/public/mojom/content_security_policy.mojom-shared.h"
#include "ui/webui/tracked_element/tracked_element_handler_document_singleton.h"
#if BUILDFLAG(IS_MAC)
#include "chrome/browser/global_keyboard_shortcuts_mac.h"
#endif
#include "components/strings/grit/components_strings.h"
#include "components/user_education/webui/help_bubble_handler.h"
#include "components/user_education/webui/user_education.mojom.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/webui/resources/grit/webui_resources.h"
#include "ui/webui/webui_util.h"

ReadAnythingUIUntrustedConfig::ReadAnythingUIUntrustedConfig()
    : DefaultTopChromeWebUIConfig(
          content::kChromeUIUntrustedScheme,
          chrome::kChromeUIUntrustedReadAnythingSidePanelHost) {}

ReadAnythingUIUntrustedConfig::~ReadAnythingUIUntrustedConfig() = default;

ReadAnythingUntrustedUI::ReadAnythingUntrustedUI(content::WebUI* web_ui)
    : UntrustedTopChromeWebUIController(web_ui) {
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      web_ui->GetWebContents()->GetBrowserContext(),
      chrome::kChromeUIUntrustedReadAnythingSidePanelURL);
  static constexpr webui::LocalizedString kLocalizedStrings[] = {
      {"readAnythingTabTitle", IDS_READING_MODE_TITLE},
      {"readAnythingPageTitle", IDS_READING_MODE_PAGE_TITLE},
      {"notSelectableHeader", IDS_READING_MODE_NOT_SELECTABLE_HEADER},
      {"emptyStateHeader", IDS_READING_MODE_EMPTY_STATE_HEADER},
      {"emptyStateTranslationHeader",
       IDS_READING_MODE_EMPTY_STATE_TRANSLATION_HEADER},
      {"emptyStateSubheader", IDS_READING_MODE_EMPTY_STATE_SUBHEADER},
      {"readAnythingLoadingMessage", IDS_READ_ANYTHING_LOADING},
      {"lineSpacingTitle", IDS_READING_MODE_LINE_SPACING_COMBOBOX_LABEL},
      {"fontNameTitle", IDS_READING_MODE_FONT_NAME_COMBOBOX_LABEL},
      {"appearanceTitle", IDS_READING_MODE_APPEARANCE_LABEL},
      {"audioTitle", IDS_READING_MODE_AUDIO_LABEL},
      {"textSettingsTitle", IDS_READING_MODE_TEXT_STYLE_LABEL},
      {"mediaTitle", IDS_READING_MODE_MEDIA_LABEL},
      {"toolsLabel", IDS_READING_MODE_TOOLS_LABEL},
      {"themeTitle", IDS_READING_MODE_COLORS_COMBOBOX_LABEL},
      {"letterSpacingTitle", IDS_READING_MODE_LETTER_SPACING_COMBOBOX_LABEL},
      {"fontSizeTitle", IDS_READING_MODE_FONT_SIZE},
      {"defaultColorTitle", IDS_READING_MODE_DEFAULT_COLOR_LABEL},
      {"lightColorTitle", IDS_READING_MODE_LIGHT_COLOR_LABEL},
      {"darkColorTitle", IDS_READING_MODE_DARK_COLOR_LABEL},
      {"yellowColorTitle", IDS_READING_MODE_YELLOW_COLOR_LABEL},
      {"blueColorTitle", IDS_READING_MODE_BLUE_COLOR_LABEL},
      {"highContrastColorTitle", IDS_READING_MODE_HIGH_CONTRAST_COLOR_LABEL},
      {"lowContrastLightColorTitle",
       IDS_READING_MODE_LOW_CONTRAST_LIGHT_COLOR_LABEL},
      {"lowContrastDarkColorTitle",
       IDS_READING_MODE_LOW_CONTRAST_DARK_COLOR_LABEL},
      {"fontResetTitle", IDS_READING_MODE_FONT_RESET},
      {"fontResetTooltip", IDS_READING_MODE_FONT_RESET_TOOLTIP},
      {"autoHighlightTitle", IDS_READING_MODE_AUTO_HIGHLIGHT_LABEL},
      {"wordHighlightTitle", IDS_READING_MODE_WORD_HIGHLIGHT_LABEL},
      {"phraseHighlightTitle", IDS_READING_MODE_PHRASE_HIGHLIGHT_LABEL},
      {"sentenceHighlightTitle", IDS_READING_MODE_SENTENCE_HIGHLIGHT_LABEL},
      {"noHighlightTitle", IDS_READING_MODE_OFF_HIGHLIGHT_LABEL},
      {"turnLineFocusOffTitle", IDS_READING_MODE_TURN_LINE_FOCUS_OFF_LABEL},
      {"lineFocusWindowHeading", IDS_READING_MODE_LINE_FOCUS_WINDOW_HEADING},
      {"lineFocusStyleHeading", IDS_READING_MODE_LINE_FOCUS_STYLE_HEADING},
      {"lineFocusOneLineTitle", IDS_READING_MODE_LINE_FOCUS_SMALL_FOCUS_LABEL},
      {"lineFocusOneLineAriaLabel",
       IDS_READING_MODE_LINE_FOCUS_SMALL_FOCUS_LABEL_SCREENREADER},
      {"lineFocusThreeLineTitle",
       IDS_READING_MODE_LINE_FOCUS_MEDIUM_FOCUS_LABEL},
      {"lineFocusThreeLineAriaLabel",
       IDS_READING_MODE_LINE_FOCUS_MEDIUM_FOCUS_LABEL_SCREENREADER},
      {"lineFocusFiveLineTitle", IDS_READING_MODE_LINE_FOCUS_LARGE_FOCUS_LABEL},
      {"lineFocusFiveLineAriaLabel",
       IDS_READING_MODE_LINE_FOCUS_LARGE_FOCUS_LABEL_SCREENREADER},
      {"lineFocusUnderlineTitle", IDS_READING_MODE_LINE_FOCUS_UNDERLINE_LABEL},
      {"lineFocusUnderlineAriaLabel",
       IDS_READING_MODE_LINE_FOCUS_UNDERLINE_LABEL_SCREENREADER},
      {"lineFocusLineHeading", IDS_READING_MODE_LINE_FOCUS_LINE_HEADING},
      {"lineFocusMovementHeading",
       IDS_READING_MODE_LINE_FOCUS_MOVEMENT_HEADING},
      {"lineFocusStaticLineTitle",
       IDS_READING_MODE_LINE_FOCUS_STATIC_LINE_LABEL},
      {"lineFocusStaticTitle", IDS_READING_MODE_LINE_FOCUS_STATIC_LABEL},
      {"lineFocusStaticAriaLabel",
       IDS_READING_MODE_LINE_FOCUS_STATIC_LABEL_SCREENREADER},
      {"lineFocusCursorLineTitle",
       IDS_READING_MODE_LINE_FOCUS_CURSOR_LINE_LABEL},
      {"lineFocusCursorLineAriaLabel",
       IDS_READING_MODE_LINE_FOCUS_CURSOR_LINE_LABEL_SCREENREADER},
      {"lineFocusOffTitle", IDS_READING_MODE_LINE_FOCUS_OFF_LABEL},
      {"lineFocusOffAriaLabel",
       IDS_READING_MODE_LINE_FOCUS_OFF_LABEL_SCREENREADER},
      {"lineFocusOnTitle", IDS_READING_MODE_LINE_FOCUS_ON_LABEL},
      {"lineFocusOnAriaLabel",
       IDS_READING_MODE_LINE_FOCUS_ON_LABEL_SCREENREADER},
      {"turnHighlightOff", IDS_READING_MODE_TURN_HIGHLIGHT_OFF},
      {"turnHighlightOn", IDS_READING_MODE_TURN_HIGHLIGHT_ON},
      {"lineFocusShortcutLabel", IDS_READING_MODE_LINE_FOCUS_SHORTCUT_LABEL},
      {"lineSpacingStandardTitle", IDS_READING_MODE_SPACING_COMBOBOX_STANDARD},
      {"lineSpacingLooseTitle", IDS_READING_MODE_SPACING_COMBOBOX_LOOSE},
      {"lineSpacingVeryLooseTitle",
       IDS_READING_MODE_SPACING_COMBOBOX_VERY_LOOSE},
      {"letterSpacingStandardTitle",
       IDS_READING_MODE_SPACING_COMBOBOX_STANDARD},
      {"letterSpacingWideTitle", IDS_READING_MODE_SPACING_COMBOBOX_WIDE},
      {"letterSpacingVeryWideTitle",
       IDS_READING_MODE_SPACING_COMBOBOX_VERY_WIDE},
      {"playDescription", IDS_READING_MODE_PLAY_DESCRIPTION},
      {"playAriaLabel", IDS_READING_MODE_PLAY_SPEECH},
      {"stopLabel", IDS_READING_MODE_STOP_SPEECH},
      {"playTooltip", IDS_READING_MODE_PLAY_TOOLTIP},
      {"previewTooltip", IDS_READING_MODE_PREVIEW_TOOLTIP},
      {"previewVoiceLabel", IDS_READING_MODE_PREVIEW_VOICE_LABEL},
      {"pauseTooltip", IDS_READING_MODE_PAUSE_TOOLTIP},
      {"previousSentenceLabel", IDS_READING_MODE_NAVIGATE_PREVIOUS_SENTENCE},
      {"nextSentenceLabel", IDS_READING_MODE_NAVIGATE_NEXT_SENTENCE},
      {"settingsLabel", IDS_READING_MODE_SETTINGS},
      {"translateLabel", IDS_READING_MODE_TRANSLATE},
      {"sendFeedbackLabel", IDS_READING_MODE_SEND_FEEDBACK_LABEL},
      {"voiceSpeedLabel", IDS_READING_MODE_VOICE_SPEED},
      {"voiceHighlightLabel", IDS_READING_MODE_VOICE_HIGHLIGHT},
      {"voiceSpeedWithRateLabel", IDS_READING_MODE_VOICE_SPEED_WITH_RATE},
      {"voiceSpeedOptionTitle", IDS_READING_MODE_VOICE_SPEED_OPTION_TITLE},
      {"voiceSelectionLabel", IDS_READING_MODE_VOICE_SELECTION},
      {"systemVoiceLabel", IDS_READING_MODE_SYSTEM_VOICE},
      {"increaseFontSizeLabel",
       IDS_READING_MODE_INCREASE_FONT_SIZE_BUTTON_LABEL},
      {"decreaseFontSizeLabel",
       IDS_READING_MODE_DECREASE_FONT_SIZE_BUTTON_LABEL},
      {"increaseFontSizeAnnouncement",
       IDS_READING_MODE_INCREASE_FONT_SIZE_ANNOUNCEMENT},
      {"decreaseFontSizeAnnouncement",
       IDS_READING_MODE_DECREASE_FONT_SIZE_ANNOUNCEMENT},
      {"disableLinksLabel", IDS_READING_MODE_DISABLE_LINKS_BUTTON_LABEL},
      {"enableLinksLabel", IDS_READING_MODE_ENABLE_LINKS_BUTTON_LABEL},
      {"imagesLabel", IDS_READING_MODE_IMAGES_LABEL},
      {"disableImagesLabel", IDS_READING_MODE_DISABLE_IMAGES_BUTTON_LABEL},
      {"enableImagesLabel", IDS_READING_MODE_ENABLE_IMAGES_BUTTON_LABEL},
      {"pinLabel", IDS_READING_MODE_PIN_LABEL},
      {"disablePinLabel", IDS_READING_MODE_DISABLE_PIN_BUTTON_LABEL},
      {"enablePinLabel", IDS_READING_MODE_ENABLE_PIN_BUTTON_LABEL},
      {"readingModeToolbarLabel", IDS_READING_MODE_TOOLBAR_LABEL},
      {"readingModeReadAloudToolbarLabel",
       IDS_READING_MODE_READ_ALOUD_TOOLBAR_LABEL},
      {"readingModeVoicePreviewText", IDS_READING_MODE_VOICE_PREVIEW_STRING},
      {"readingModeVoiceMenuDownloading",
       IDS_READING_MODE_VOICE_MENU_DOWNLOADING},
      {"readingModeFontLoadingText", IDS_READING_MODE_FONT_LOADING_STRING},
      {"readingModeLanguageMenu", IDS_READING_MODE_LANGUAGE_MENU},
      {"readingModeLanguageMenuTitle", IDS_READING_MODE_LANGUAGE_MENU_TITLE},
      {"readingModeLanguageMenuClose", IDS_READING_MODE_LANGUAGE_MENU_CLOSE},
      {"readingModeLanguageMenuSearchLabel",
       IDS_READING_MODE_LANGUAGE_MENU_SEARCH_LABEL},
      {"readingModeLanguageMenuSearchClear",
       IDS_READING_MODE_LANGUAGE_MENU_SEARCH_CLEAR},
      {"readingModeLanguageMenuDownloading",
       IDS_READING_MODE_LANGUAGE_MENU_DOWNLOADING},
      {"readingModeLanguageMenuVoicesUnavailable",
       IDS_READING_MODE_LANGUAGE_MENU_VOICES_UNAVAILABLE},
      {"readingModeLanguageMenuNoInternet",
       IDS_READING_MODE_LANGUAGE_MENU_NO_INTERNET},
      {"readingModeVoiceMenuNoInternet",
       IDS_READING_MODE_VOICE_MENU_NO_INTERNET},
      {"readingModeLanguageMenuNoSpace",
       IDS_READING_MODE_LANGUAGE_MENU_NO_SPACE},
      {"readingModeLanguageMenuNoSpaceButVoicesExist",
       IDS_READING_MODE_LANGUAGE_MENU_NO_SPACE_BUT_VOICES_EXIST},
      {"readingModeVoiceMenuNoSpace", IDS_READING_MODE_VOICE_MENU_NO_SPACE},
      {"previewVoiceAccessibilityLabel",
       IDS_READING_MODE_VOICE_MENU_PREVIEW_LANGUAGE},
      {"languageMenuNoResults", IDS_READING_MODE_LANGUAGE_MENU_NO_RESULTS},
      {"readingModeVoiceDownloadedTitle",
       IDS_READING_MODE_VOICE_DOWNLOADED_TITLE},
      {"readingModeLanguageMenuItemLabel",
       IDS_READING_MODE_LANGUAGE_MENU_ITEM_LABEL},
      {"readingModeVoiceDownloadedMessage",
       IDS_READING_MODE_VOICE_DOWNLOADED_MESSAGE},
      {"menu", IDS_MENU},
      {"newBadgeLabel", IDS_NEW_BADGE},
      {"selected", IDS_READING_MODE_ITEM_SELECTED},
      {"allocationError", IDS_READING_MODE_LANGUAGE_MENU_NO_SPACE},
      {"allocationErrorHighQuality",
       IDS_READING_MODE_LANGUAGE_MENU_NO_SPACE_BUT_VOICES_EXIST},
      {"allocationErrorNoVoices", IDS_READING_MODE_TOAST_NO_SPACE},
      {"languageMenuDownloadFailed",
       IDS_READING_MODE_LANGUAGE_MENU_DOWNLOAD_FAILED},
      {"cantUseReadAloud", IDS_READING_MODE_CANT_USE_READ_ALOUD},
      {"lineFocusLabel", IDS_READING_MODE_LINE_FOCUS_LABEL},
      {"sidePanelLabel", IDS_READING_MODE_SIDE_PANEL_LABEL},
      {"fullScreenLabel", IDS_READING_MODE_FULL_SCREEN_LABEL},
      {"fullPageLabel", IDS_READING_MODE_VIEW_FULL_PAGE_LABEL},
      {"viewLabel", IDS_READING_MODE_VIEW_LABEL},
      {"linksLabel", IDS_READING_MODE_LINKS_LABEL},
      {"aiPlaybackTurnOn", IDS_READING_MODE_AI_PLAYBACK_TURN_ON},
      {"aiPlaybackTurnOff", IDS_READING_MODE_AI_PLAYBACK_TURN_OFF},
      {"aiPlaybackHeaderTitle", IDS_READING_MODE_AI_PLAYBACK_HEADER_TITLE},
      {"aiPlaybackFeedbackUseful",
       IDS_READING_MODE_AI_PLAYBACK_FEEDBACK_USEFUL},
      {"aiPlaybackFeedbackNotUseful",
       IDS_READING_MODE_AI_PLAYBACK_FEEDBACK_NOT_USEFUL},
      {"aiPlaybackFeedbackDialogTitle",
       IDS_READING_MODE_AI_PLAYBACK_FEEDBACK_DIALOG_TITLE},
      {"aiPlaybackFeedbackDialogSubtitle",
       IDS_READING_MODE_AI_PLAYBACK_FEEDBACK_DIALOG_SUBTITLE},
      {"aiPlaybackFeedbackOtherSubtitle",
       IDS_READING_MODE_AI_PLAYBACK_FEEDBACK_OTHER_SUBTITLE},
      {"aiPlaybackFeedbackOtherPlaceholder",
       IDS_READING_MODE_AI_PLAYBACK_FEEDBACK_OTHER_PLACEHOLDER},
      {"aiPlaybackFeedbackSubmit",
       IDS_READING_MODE_AI_PLAYBACK_FEEDBACK_SUBMIT},
      {"aiPlaybackFeedbackBack", IDS_ACCNAME_BACK},
      {"aiPlaybackFeedbackReasonNotFactuallyCorrect",
       IDS_READING_MODE_AI_PLAYBACK_FEEDBACK_REASON_NOT_FACTUALLY_CORRECT},
      {"aiPlaybackFeedbackReasonBadVoice",
       IDS_READING_MODE_AI_PLAYBACK_FEEDBACK_REASON_BAD_VOICE},
      {"aiPlaybackFeedbackReasonNotEngaging",
       IDS_READING_MODE_AI_PLAYBACK_FEEDBACK_REASON_NOT_ENGAGING},
      {"aiPlaybackFeedbackReasonOffensive",
       IDS_READING_MODE_AI_PLAYBACK_FEEDBACK_REASON_OFFENSIVE},
      {"aiPlaybackFeedbackReasonTechnicalIssue",
       IDS_READING_MODE_AI_PLAYBACK_FEEDBACK_REASON_TECHNICAL_ISSUE},
      {"aiPlaybackFeedbackReasonOther",
       IDS_READING_MODE_AI_PLAYBACK_FEEDBACK_REASON_OTHER},
      {"voiceLabel", IDS_READING_MODE_VOICE_LABEL},
      {"accentMenuLabel", IDS_READING_MODE_ACCENT_MENU_LABEL},
      {"accentMenuClose", IDS_READING_MODE_ACCENT_MENU_CLOSE},
      {"menuItemOpensDialogLabel", IDS_READING_MODE_MENU_ITEM_OPENS_DIALOG},
      {"cancel", IDS_CANCEL},
      {"save", IDS_SAVE},
  };
  for (const auto& str : kLocalizedStrings) {
    webui::AddLocalizedString(source, str.name, str.id);
  }
  ui::Accelerator reading_mode_accelerator;
  std::u16string reading_mode_shortcut;
  if (GetAcceleratorForCommandId(IDC_SHOW_READING_MODE_KEYBOARD,
                                 &reading_mode_accelerator)) {
    reading_mode_shortcut = reading_mode_accelerator.GetShortcutText();
  }

  source->AddString("readingModeClose",
                    l10n_util::GetStringFUTF16(IDS_READING_MODE_CLOSE,
                                               reading_mode_shortcut));

  // Rather than call `webui::SetupWebUIDataSource`, manually set up source
  // here. This ensures that if CSPs change in a way that is safe for chrome://
  // but not chrome-untrusted://, ReadAnythingUntrustedUI does not inherit them.
  source->UseStringsJs();
  source->EnableReplaceI18nInJS();
  source->AddResourcePath("test_loader.js", IDR_WEBUI_JS_TEST_LOADER_JS);
  source->AddResourcePath("test_loader_util.js",
                          IDR_WEBUI_JS_TEST_LOADER_UTIL_JS);
  source->AddResourcePath("test_loader.html", IDR_WEBUI_TEST_LOADER_HTML);
  webui::EnableTrustedTypesCSP(source);
  source->AddResourcePaths(kSidePanelReadAnythingResources);
  source->SetDefaultResource(
      IDR_SIDE_PANEL_READ_ANYTHING_APP_READ_ANYTHING_HTML);
  source->AddResourcePaths(kSidePanelSharedResources);
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ScriptSrc,
      "script-src 'self' chrome-untrusted://resources "
      "chrome-untrusted://webui-test https://translate.googleapis.com "
      "https://translate.google.com;");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ConnectSrc,
      "connect-src 'self' https://translate.googleapis.com "
      "https://translate.google.com;");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::StyleSrc,
      "style-src 'self' chrome-untrusted://resources chrome-untrusted://theme "
      "https://fonts.googleapis.com https://www.gstatic.com 'unsafe-inline';");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::FontSrc,
      "font-src 'self' chrome-untrusted://resources "
      "https://fonts.gstatic.com;");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ImgSrc,
      "img-src 'self' data: chrome://resources https: "
      "chrome-untrusted://resources;");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::TrustedTypes,
      "trusted-types goog#html lit-html-desktop "
      "static-types "
      "parse-html-subset polymer-html-literal "
      "polymer-template-event-attribute-policy;");
  raw_ptr<Profile> profile = Profile::FromWebUI(web_ui);
  source->AddBoolean("canShowFeedback", chrome::CanShowFeedback(profile));

  // Inline AI feedback submits silently and rejects OTR profiles. Evaluated at
  // load time like `canShowFeedback`; the page handler enforces live changes.
  source->AddBoolean(
      "aiPlaybackFeedbackAllowed",
      !profile->IsOffTheRecord() && chrome::CanSubmitFeedback(profile));
  source->AddBoolean("aiPlaybackFeedbackOtherEnabled",
                     features::IsReadAnythingAiPlaybackFeedbackOtherEnabled());
  source->AddBoolean("smartSpacingMetricsEnabled",
                     features::IsReadAnythingSmartSpacingMetricsEnabled());

  // If the ThemeSource isn't added here, since Read Anything is
  // chrome-untrusted, it will be unable to load stylesheets until a new tab
  // is opened.
  content::URLDataSource::Add(profile, std::make_unique<ThemeSource>(
                                           profile, /*serve_untrusted=*/true));

  ui::TrackedElementHandlerDocumentSingleton::Register(
      this,
      std::vector<ui::ElementIdentifier>{
          kReadAnythingViewModeElementId, kReadAnythingSettingsButtonElementId,
          kReadAnythingAiPlaybackToggleElementId});
}

ReadAnythingUntrustedUI::~ReadAnythingUntrustedUI() = default;

WEB_UI_CONTROLLER_TYPE_IMPL(ReadAnythingUntrustedUI)

void ReadAnythingUntrustedUI::BindInterface(
    mojo::PendingReceiver<read_anything::mojom::UntrustedPageHandlerFactory>
        receiver) {
  read_anything_page_factory_receiver_.reset();
  read_anything_page_factory_receiver_.Bind(std::move(receiver));
}

void ReadAnythingUntrustedUI::BindInterface(
    mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandlerFactory>
        receiver) {
  help_bubble_handler_factory_receiver_.reset();
  help_bubble_handler_factory_receiver_.Bind(std::move(receiver));
}

void ReadAnythingUntrustedUI::BindInterface(
    mojo::PendingReceiver<
        user_education::mojom::UserEducationMixedTrustHandlerFactory>
        receiver) {
  user_education_handler_factory_receiver_.reset();
  user_education_handler_factory_receiver_.Bind(std::move(receiver));
}

void ReadAnythingUntrustedUI::CreateHelpBubbleHandler(
    mojo::PendingRemote<help_bubble::mojom::HelpBubbleClient> client,
    mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandler> handler) {
  help_bubble_handler_ = std::make_unique<user_education::HelpBubbleHandler>(
      std::move(handler), std::move(client),
      ui::TrackedElementHandlerDocumentSingleton::GetOrCreate(
          web_ui()->GetRenderFrameHost()));
}

void ReadAnythingUntrustedUI::CreateUserEducationMixedTrustHandler(
    mojo::PendingReceiver<user_education::mojom::UserEducationMixedTrustHandler>
        handler) {
  user_education_handler_ = std::make_unique<UserEducationMixedTrustHandler>(
      std::move(handler), web_ui()->GetWebContents());
}

void ReadAnythingUntrustedUI::CreateUntrustedPageHandler(
    mojo::PendingRemote<read_anything::mojom::UntrustedPage> page,
    mojo::PendingReceiver<read_anything::mojom::UntrustedPageHandler>
        receiver) {
  CHECK(page, base::NotFatalUntil::M162);
  read_anything_untrusted_page_handler_ =
      std::make_unique<ReadAnythingUntrustedPageHandler>(
          std::move(page), std::move(receiver), web_ui(),
          /*use_screen_ai_service=*/true);
}

void ReadAnythingUntrustedUI::ShouldShowUI() {
  // Show the UI after the Side Panel content has loaded.
  if (embedder()) {
    embedder()->ShowUI();
  }
}
