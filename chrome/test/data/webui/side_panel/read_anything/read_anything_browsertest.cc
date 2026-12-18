// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string_view>
#include <vector>

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/read_anything/read_anything_entry_point_controller.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "components/prefs/pref_service.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_features.mojom.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/ui/ui_features.h"
#endif

class ReadAnythingMochaBrowserTest : public WebUIMochaBrowserTest {
 protected:
  ReadAnythingMochaBrowserTest() {
    set_test_loader_host(chrome::kChromeUIUntrustedReadAnythingSidePanelHost);
    set_test_loader_scheme(content::kChromeUIUntrustedScheme);
    scoped_feature_list_.InitWithFeatures(
        {}, {features::kReadAnythingReadAloudPhraseHighlighting});
  }

  void RunSidePanelTest(const std::string& file, const std::string& trigger) {
    read_anything::ReadAnythingEntryPointController::ShowUI(
        browser(), ReadAnythingOpenTrigger::kAppMenu,
        read_anything::ReadAnythingEntryPointController::Presentation::
            kSidePanel);
    auto* side_panel_ui = SidePanelUI::From(browser());
    auto* web_contents =
        side_panel_ui->GetWebContentsForTest(SidePanelEntryId::kReadAnything);
    ASSERT_TRUE(web_contents);

    content::WaitForLoadStop(web_contents);

    ASSERT_TRUE(RunTestOnWebContents(web_contents, file, trigger, true));
    side_panel_ui->Close();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

using ReadAnythingMochaTest = ReadAnythingMochaBrowserTest;

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, Speech) {
  RunSidePanelTest("side_panel/read_anything/speech_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, PlayOnOpen) {
  RunSidePanelTest("side_panel/read_anything/play_on_open_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, SpeechPresentationRules) {
  RunSidePanelTest("side_panel/read_anything/speech_presentation_rules_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, NodeStore) {
  RunSidePanelTest("side_panel/read_anything/node_store_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, TranslatedSelectionMapper) {
  RunSidePanelTest(
      "side_panel/read_anything/translated_selection_mapper_test.js",
      "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, SpeechControllerContent) {
  RunSidePanelTest("side_panel/read_anything/speech_controller_content_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, AudioMenu) {
  RunSidePanelTest("side_panel/read_anything/audio_menu_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, HighlightMenu) {
  RunSidePanelTest("side_panel/read_anything/highlight_menu_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, TextSegmenter) {
  RunSidePanelTest("side_panel/read_anything/text_segmenter_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, SpeechModel) {
  RunSidePanelTest("side_panel/read_anything/speech_model_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, ContentController) {
  RunSidePanelTest("side_panel/read_anything/content_controller_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, WordBoundaries) {
  RunSidePanelTest("side_panel/read_anything/word_boundaries_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, WordBoundariesUsedForSpeech) {
  RunSidePanelTest("side_panel/read_anything/word_boundaries_speech_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, Highlighter) {
  RunSidePanelTest("side_panel/read_anything/highlighter_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, VoiceLanguageController) {
  RunSidePanelTest("side_panel/read_anything/voice_language_controller_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, VoiceLanguageModel) {
  RunSidePanelTest("side_panel/read_anything/voice_language_model_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, SelectionController) {
  RunSidePanelTest("side_panel/read_anything/selection_controller_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, TranslatedSelectionController) {
  RunSidePanelTest(
      "side_panel/read_anything/translated_selection_controller_test.js",
      "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, BlockSelectionHighlighter) {
  RunSidePanelTest(
      "side_panel/read_anything/block_selection_highlighter_test.js",
      "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, SpeechController) {
  RunSidePanelTest("side_panel/read_anything/speech_controller_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, Common) {
  RunSidePanelTest("side_panel/read_anything/common_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, RectCalculations) {
  RunSidePanelTest("side_panel/read_anything/rect_calculations_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, Logger) {
  RunSidePanelTest("side_panel/read_anything/read_anything_logger_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, AppContent) {
  RunSidePanelTest("side_panel/read_anything/app_content_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, AppLineFocus) {
  RunSidePanelTest("side_panel/read_anything/app_line_focus_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, VoiceSelectionMenu) {
  RunSidePanelTest("side_panel/read_anything/voice_selection_menu_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, VoiceSelectionDialog) {
  RunSidePanelTest("side_panel/read_anything/voice_selection_dialog_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, VoiceLanguageUtil) {
  RunSidePanelTest(
      "side_panel/read_anything/voice_language_conversions_test.js",
      "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, VoiceMenuDisplay) {
  RunSidePanelTest("side_panel/read_anything/voice_menu_display_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, VoiceNatureNaming) {
  RunSidePanelTest("side_panel/read_anything/voice_nature_naming_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, KeyboardUtil) {
  RunSidePanelTest("side_panel/read_anything/keyboard_util_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, VoiceNotificationManager) {
  RunSidePanelTest(
      "side_panel/read_anything/voice_notification_manager_test.js",
      "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, FontSize) {
  RunSidePanelTest("side_panel/read_anything/font_size_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, FontMenu) {
  RunSidePanelTest("side_panel/read_anything/font_menu_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, TextMenu) {
  RunSidePanelTest("side_panel/read_anything/text_menu_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, SimpleActionMenu) {
  RunSidePanelTest("side_panel/read_anything/simple_action_menu_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, GroupedActionMenu) {
  RunSidePanelTest("side_panel/read_anything/grouped_action_menu_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, AppearanceMenu) {
  RunSidePanelTest("side_panel/read_anything/appearance_menu_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, MediaMenu) {
  RunSidePanelTest("side_panel/read_anything/media_menu_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, ColorMenu) {
  RunSidePanelTest("side_panel/read_anything/color_menu_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, LineFocusMenu) {
  RunSidePanelTest("side_panel/read_anything/line_focus_menu_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, LetterSpacing) {
  RunSidePanelTest("side_panel/read_anything/letter_spacing_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, LineSpacing) {
  RunSidePanelTest("side_panel/read_anything/line_spacing_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, Movement) {
  RunSidePanelTest("side_panel/read_anything/movement_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, Toolbar) {
  RunSidePanelTest("side_panel/read_anything/toolbar_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, AppReceivesToolbarChanges) {
  RunSidePanelTest(
      "side_panel/read_anything/app_receives_toolbar_changes_test.js",
      "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, AppStyleUpdater) {
  RunSidePanelTest("side_panel/read_anything/app_style_updater_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, LanguageDisplay) {
  RunSidePanelTest("side_panel/read_anything/language_display_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, AccentMenu) {
  RunSidePanelTest("side_panel/read_anything/accent_menu_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, AiFeedbackDialog) {
  RunSidePanelTest("side_panel/read_anything/ai_feedback_dialog_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, AiPlaybackController) {
  RunSidePanelTest("side_panel/read_anything/ai_playback_controller_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, AiPlaybackHeader) {
  RunSidePanelTest("side_panel/read_anything/ai_playback_header_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, LanguageMenu) {
  RunSidePanelTest("side_panel/read_anything/language_menu_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, LanguageToast) {
  RunSidePanelTest("side_panel/read_anything/language_toast_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, RateMenu) {
  RunSidePanelTest("side_panel/read_anything/rate_menu_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, LineFocusController) {
  RunSidePanelTest("side_panel/read_anything/line_focus_controller_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, LineFocusStyleMode) {
  RunSidePanelTest("side_panel/read_anything/line_focus_style_mode_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, LineFocusMoveMode) {
  RunSidePanelTest("side_panel/read_anything/line_focus_move_mode_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, LineFocusTextBoundsTracker) {
  RunSidePanelTest(
      "side_panel/read_anything/line_focus_text_bounds_tracker_test.js",
      "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, DomQueries) {
  RunSidePanelTest("side_panel/read_anything/dom_queries_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, ReadAloudNodeStore) {
  RunSidePanelTest("side_panel/read_anything/read_aloud_node_store_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, ReadAloudNode) {
  RunSidePanelTest("side_panel/read_anything/read_aloud_node_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, ReadAloudModel) {
  RunSidePanelTest("side_panel/read_anything/read_aloud_model_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, TtsVoiceFiltering) {
  RunSidePanelTest("side_panel/read_anything/tts_voice_filtering_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, WebSpeechTtsClient) {
  RunSidePanelTest("side_panel/read_anything/webspeech_tts_client_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, PresentationMenu) {
  RunSidePanelTest("side_panel/read_anything/presentation_menu_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, SettingsMenu) {
  RunSidePanelTest("side_panel/read_anything/settings_menu_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, ChunkSelector) {
  RunSidePanelTest("side_panel/read_anything/chunk_selector_test.js",
                   "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingMochaTest, SmartSpacing) {
  RunSidePanelTest("side_panel/read_anything/smart_spacing_test.js",
                   "mocha.run()");
}

class ReadAnythingWithReadabilityMochaTest
    : public ReadAnythingMochaBrowserTest {
 protected:
  ReadAnythingWithReadabilityMochaTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kReadAnythingWithReadability}, {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ReadAnythingWithReadabilityMochaTest,
                       ReadabilityImageClassifier) {
  RunSidePanelTest(
      "side_panel/read_anything/readability_image_classifier_test.js",
      "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ReadAnythingWithReadabilityMochaTest,
                       ReadabilityContentProcessing) {
  RunSidePanelTest(
      "side_panel/read_anything/readability_content_processing_test.js",
      "mocha.run()");
}

class ReadAnythingFeedbackPolicyBrowserTest : public InProcessBrowserTest {
 protected:
  ReadAnythingFeedbackPolicyBrowserTest() {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    scoped_feature_list_.InitAndEnableFeature(
        features::kFeedbackDisabledDialog);
#endif
  }

  content::WebContents* OpenSidePanel(BrowserWindowInterface* target) {
    read_anything::ReadAnythingEntryPointController::ShowUI(
        target, ReadAnythingOpenTrigger::kAppMenu,
        read_anything::ReadAnythingEntryPointController::Presentation::
            kSidePanel);
    content::WebContents* web_contents =
        SidePanelUI::From(target)->GetWebContentsForTest(
            SidePanelEntryId::kReadAnything);
    EXPECT_TRUE(web_contents && content::WaitForLoadStop(web_contents));
    return web_contents;
  }

  content::EvalJsResult GetLoadTimeBoolean(content::WebContents* web_contents,
                                           std::string_view key) {
    return content::EvalJs(
        web_contents,
        content::JsReplace("import('//resources/js/load_time_data.js')"
                           ".then(m => m.loadTimeData.getBoolean($1))",
                           key));
  }

 private:
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  base::test::ScopedFeatureList scoped_feature_list_;
#endif
};

IN_PROC_BROWSER_TEST_F(ReadAnythingFeedbackPolicyBrowserTest,
                       AllowedInRegularProfile) {
  GetProfile()->GetPrefs()->SetBoolean(prefs::kUserFeedbackAllowed, true);
  content::WebContents* web_contents = OpenSidePanel(browser());
  ASSERT_TRUE(web_contents);
  EXPECT_EQ(true,
            GetLoadTimeBoolean(web_contents, "aiPlaybackFeedbackAllowed"));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingFeedbackPolicyBrowserTest,
                       DisallowedInIncognito) {
  content::WebContents* web_contents =
      OpenSidePanel(CreateIncognitoBrowser(GetProfile()));
  ASSERT_TRUE(web_contents);
  EXPECT_EQ(false,
            GetLoadTimeBoolean(web_contents, "aiPlaybackFeedbackAllowed"));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingFeedbackPolicyBrowserTest,
                       DisallowedByPolicy) {
  GetProfile()->GetPrefs()->SetBoolean(prefs::kUserFeedbackAllowed, false);
  content::WebContents* web_contents = OpenSidePanel(browser());
  ASSERT_TRUE(web_contents);
  EXPECT_EQ(false,
            GetLoadTimeBoolean(web_contents, "aiPlaybackFeedbackAllowed"));
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  EXPECT_EQ(true, GetLoadTimeBoolean(web_contents, "canShowFeedback"));
#endif
}
