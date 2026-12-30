// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/live_caption/views/caption_bubble.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "components/live_caption/caption_bubble_context.h"
#include "components/live_caption/caption_bubble_session_observer.h"
#include "components/live_caption/live_caption_bubble_settings.h"
#include "components/live_caption/pref_names.h"
#include "components/live_caption/views/caption_bubble_controller_views.h"
#include "components/live_caption/views/caption_bubble_model.h"
#include "components/live_caption/views/format_constants.h"
#include "components/live_caption/views/translation_view_wrapper.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/soda/constants.h"
#include "components/soda/soda_installer.h"
#include "components/translate/core/browser/translate_download_manager.h"
#include "content/public/test/scoped_accessibility_mode_override.h"
#include "media/base/media_switches.h"
#include "media/mojo/mojom/speech_recognition.mojom.h"
#include "media/mojo/mojom/speech_recognition_result.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/buildflags.h"
#include "ui/base/hit_test.h"
#include "ui/compositor/canvas_painter.h"
#include "ui/compositor/layer.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/native_theme/caption_style.h"
#include "ui/views/accessibility/accessibility_paint_checks.h"
#include "ui/views/accessibility/ax_update_notifier.h"
#include "ui/views/accessibility/ax_virtual_view.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/scrollbar/scroll_bar.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/paint_info.h"
#include "ui/views/test/ax_event_counter.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/mock_activation_controller.h"
#include "ui/views/test/test_views_delegate.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_utils.h"

namespace captions {
namespace {

constexpr char kEnglishLanguage[] = "en-US";

// A CaptionBubbleContext that doesn't depend on a browser window.
class FakeCaptionBubbleContext : public CaptionBubbleContext {
 public:
  FakeCaptionBubbleContext() = default;
  ~FakeCaptionBubbleContext() override = default;

  // CaptionBubbleContext:
  void GetBounds(GetBoundsCallback callback) const override {
    std::move(callback).Run(gfx::Rect(0, 0, 800, 600));
  }
  const std::string GetSessionId() const override { return "session"; }
  void Activate() override {}
  bool IsActivatable() const override { return false; }
  bool ShouldAvoidOverlap() const override { return false; }
  std::unique_ptr<CaptionBubbleSessionObserver>
  GetCaptionBubbleSessionObserver() override {
    return nullptr;
  }
  OpenCaptionSettingsCallback GetOpenCaptionSettingsCallback() override {
    return base::DoNothing();
  }
};

class CaptionBubbleTest : public views::ViewsTestBase {
 protected:
  explicit CaptionBubbleTest(
      const base::FieldTrialParams& scrollable_params = {})
      : views::ViewsTestBase(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{media::kLiveCaptionScrollable, scrollable_params},
         {media::kFeatureManagementLiveTranslateCrOS, {}}},
        {});
    // The caption bubble is a top-level widget with no parent.
    set_native_widget_type(NativeWidgetType::kDesktop);
  }

  virtual bool InitialExpandedState() const { return true; }

  void SetUp() override {
    views::ViewsTestBase::SetUp();
    // The bubble shows language names in the application locale of Translate.
    translate::TranslateDownloadManager* download_manager =
        translate::TranslateDownloadManager::GetInstance();
    original_translate_locale_ = download_manager->application_locale();
    download_manager->set_application_locale("en-US");
    pref_service_.registry()->RegisterBooleanPref(
        prefs::kLiveCaptionBubbleExpanded, false);
    pref_service_.registry()->RegisterBooleanPref(prefs::kLiveTranslateEnabled,
                                                  false);
    pref_service_.registry()->RegisterBooleanPref(prefs::kLiveCaptionEnabled,
                                                  false);
    pref_service_.registry()->RegisterStringPref(
        prefs::kLiveCaptionLanguageCode, kEnglishLanguage);
    pref_service_.registry()->RegisterLanguageTagPref(
        prefs::kLiveTranslateTargetLanguageCode,
        base::i18n::GetKnownLanguageTag("en"));

    model_ = std::make_unique<CaptionBubbleModel>(&context_, base::DoNothing());
    settings_ = std::make_unique<LiveCaptionBubbleSettings>(&pref_service_);
    settings_->SetLiveCaptionBubbleExpanded(InitialExpandedState());

#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
    activation_controller_ =
        std::make_unique<views::test::MockActivationController>();
#endif

    auto bubble = std::make_unique<CaptionBubble>(
        settings_.get(),
        std::make_unique<TranslationViewWrapper>(settings_.get()),
        /*application_locale=*/std::string(),
        /*destroyed_callback=*/base::DoNothing());
    bubble_ = bubble.get();
#if BUILDFLAG(IS_CHROMEOS)
    // The caption bubble has no parent, so give its widget a context.
    test_views_delegate()->set_context(GetContext());
#endif
    widget_ = views::BubbleDialogDelegateView::CreateBubble(std::move(bubble));
    widget_->Show();
    bubble_->SetModel(model_.get());
  }

  void TearDown() override {
    bubble_->SetModel(nullptr);
    // Clear the pointers before the widget deletes itself and the bubble.
    views::Widget* widget = widget_;
    bubble_ = nullptr;
    widget_ = nullptr;
    widget->CloseNow();
#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
    activation_controller_.reset();
#endif
    model_.reset();
    settings_.reset();
    translate::TranslateDownloadManager::GetInstance()->set_application_locale(
        original_translate_locale_);
    views::ViewsTestBase::TearDown();
  }

  void AddLine(const std::string& text) {
    model_->SetPartialText(text);
    model_->CommitPartialText();
  }

  void SyncWidgetSizeAndLayout() {
    if (widget_->GetRootView()->size() !=
        widget_->GetWindowBoundsInScreen().size()) {
      widget_->OnNativeWidgetSizeChanged(
          widget_->GetWindowBoundsInScreen().size());
    }
    views::test::RunScheduledLayout(widget_);
  }

  void AddOverflowingLines(const char* prefix = "ABCDEF") {
    for (int i = 0; i < 64; ++i) {
      AddLine(base::StringPrintf("%s %d ", prefix, i));
    }
    SyncWidgetSizeAndLayout();
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  std::string original_translate_locale_;
  TestingPrefServiceSimple pref_service_;
  FakeCaptionBubbleContext context_;
  std::unique_ptr<CaptionBubbleModel> model_;
  std::unique_ptr<LiveCaptionBubbleSettings> settings_;
#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
  std::unique_ptr<views::test::MockActivationController> activation_controller_;
#endif
  raw_ptr<CaptionBubble> bubble_ = nullptr;
  raw_ptr<views::Widget> widget_ = nullptr;
};

// Adding text must not move the bubble.
TEST_F(CaptionBubbleTest, NoWiggleOnResize) {
  AddLine("The first line of text.");
  views::test::RunScheduledLayout(widget_);
  gfx::Point initial_origin = widget_->GetWindowBoundsInScreen().origin();

  AddLine("A new line of text.");
  views::test::RunScheduledLayout(widget_);

  gfx::Point new_origin = widget_->GetWindowBoundsInScreen().origin();
  EXPECT_EQ(initial_origin, new_origin);
}

// The source language button is shared by all models, so it has to show the
// language of the model being displayed rather than the language that was
// detected last. Regression test for crbug.com/573614372.
TEST_F(CaptionBubbleTest, SourceLanguageFollowsModel) {
  views::MdTextButton* source_language_button =
      bubble_->GetTranslationViewWrapperForTesting()
          ->GetSourceLanguageButtonForTesting();
  EXPECT_EQ(u"English", source_language_button->GetText());

  CaptionBubbleModel french_model(&context_, base::DoNothing());
  CaptionBubbleModel german_model(&context_, base::DoNothing());
  CaptionBubbleModel undetected_model(&context_, base::DoNothing());

  // A language that is detected while a model is not displayed is not lost.
  french_model.SetLanguage("fr-FR");
  EXPECT_EQ(u"English", source_language_button->GetText());
  bubble_->SetModel(&french_model);
  EXPECT_EQ(u"French (auto-detected)", source_language_button->GetText());

  // A model is in the Live Caption language until another one is detected.
  bubble_->SetModel(&german_model);
  EXPECT_EQ(u"English", source_language_button->GetText());
  german_model.SetLanguage("de-DE");
  EXPECT_EQ(u"German (auto-detected)", source_language_button->GetText());

  // Going back to a model shows its language without a new detection.
  bubble_->SetModel(&french_model);
  EXPECT_EQ(u"French (auto-detected)", source_language_button->GetText());
  bubble_->SetModel(&undetected_model);
  EXPECT_EQ(u"English", source_language_button->GetText());
  bubble_->SetModel(&german_model);
  EXPECT_EQ(u"German (auto-detected)", source_language_button->GetText());

  // The previous language is not kept while the bubble has no model.
  bubble_->SetModel(nullptr);
  EXPECT_EQ(u"English", source_language_button->GetText());

  // Speech recognition restarts when the Live Caption language changes, so the
  // language that was detected before no longer applies to the model.
  bubble_->SetModel(&german_model);
  EXPECT_EQ(u"German (auto-detected)", source_language_button->GetText());
  pref_service_.SetString(prefs::kLiveCaptionLanguageCode, "es-ES");
  EXPECT_EQ(u"Spanish", source_language_button->GetText());
  bubble_->SetModel(&undetected_model);
  EXPECT_EQ(u"Spanish", source_language_button->GetText());
  bubble_->SetModel(&german_model);
  EXPECT_EQ(u"Spanish", source_language_button->GetText());
}

// The Live Caption language applies to all media streams, so changing it also
// resets the languages that were detected for the models that are not
// displayed.
TEST_F(CaptionBubbleTest, LiveCaptionLanguageChangeResetsAllModels) {
  FakeCaptionBubbleContext other_context;
  LiveCaptionBubbleSettings settings(&pref_service_);
  CaptionBubbleControllerViews controller(
      &settings, /*application_locale=*/std::string(),
      std::make_unique<TranslationViewWrapper>(&settings));
  views::MdTextButton* source_language_button =
      controller.GetCaptionBubbleForTesting()
          ->GetTranslationViewWrapperForTesting()
          ->GetSourceLanguageButtonForTesting();
  const media::SpeechRecognitionResult result("Text", /*is_final=*/false);

  // German is detected for a media stream before another one is displayed.
  auto event = media::mojom::LanguageIdentificationEvent::New();
  event->language = "de-DE";
  event->asr_switch_result = media::mojom::AsrSwitchResult::kSwitchSucceeded;
  controller.OnLanguageIdentificationEvent(/*rfh=*/nullptr, &context_, event);
  EXPECT_EQ(u"German (auto-detected)", source_language_button->GetText());
  controller.OnTranscription(/*rfh=*/nullptr, &other_context, result);
  EXPECT_EQ(u"English", source_language_button->GetText());

  pref_service_.SetString(prefs::kLiveCaptionLanguageCode, "es-ES");
  EXPECT_EQ(u"Spanish", source_language_button->GetText());
  controller.OnTranscription(/*rfh=*/nullptr, &context_, result);
  EXPECT_EQ(u"Spanish", source_language_button->GetText());
}

// Language identification events from an inactive stream must not replace the
// active model or hide the visible bubble, while still recording a switched
// language for when that stream later transcribes.
TEST_F(CaptionBubbleTest, InactiveStreamLanguageIdDoesNotHijackActiveBubble) {
  FakeCaptionBubbleContext other_context;
  LiveCaptionBubbleSettings settings(&pref_service_);
  CaptionBubbleControllerViews controller(
      &settings, /*application_locale=*/std::string(),
      std::make_unique<TranslationViewWrapper>(&settings));
  views::MdTextButton* source_language_button =
      controller.GetCaptionBubbleForTesting()
          ->GetTranslationViewWrapperForTesting()
          ->GetSourceLanguageButtonForTesting();
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(controller.OnTranscription(
      /*rfh=*/nullptr, &context_,
      media::SpeechRecognitionResult("Primary", /*is_final=*/false)));
  ASSERT_TRUE(controller.IsWidgetVisibleForTesting());
  ASSERT_EQ("Primary", controller.GetBubbleLabelTextForTesting());

  auto no_switch_event = media::mojom::LanguageIdentificationEvent::New();
  no_switch_event->language = "en-US";
  no_switch_event->asr_switch_result =
      media::mojom::AsrSwitchResult::kDefaultNoSwitch;
  controller.OnLanguageIdentificationEvent(/*rfh=*/nullptr, &other_context,
                                           no_switch_event);
  EXPECT_TRUE(controller.IsWidgetVisibleForTesting());
  EXPECT_EQ("Primary", controller.GetBubbleLabelTextForTesting());

  auto switch_event = media::mojom::LanguageIdentificationEvent::New();
  switch_event->language = "fr-FR";
  switch_event->asr_switch_result =
      media::mojom::AsrSwitchResult::kSwitchSucceeded;
  controller.OnLanguageIdentificationEvent(/*rfh=*/nullptr, &other_context,
                                           switch_event);
  EXPECT_TRUE(controller.IsWidgetVisibleForTesting());
  EXPECT_EQ("Primary", controller.GetBubbleLabelTextForTesting());
  EXPECT_EQ(u"English", source_language_button->GetText());
  histogram_tester.ExpectBucketCount("Accessibility.LiveCaption.Session2",
                                     SessionEvent::kStreamStarted, 1);
  histogram_tester.ExpectBucketCount("Accessibility.LiveCaption.Session2",
                                     SessionEvent::kStreamEnded, 0);

  ASSERT_TRUE(controller.OnTranscription(
      /*rfh=*/nullptr, &other_context,
      media::SpeechRecognitionResult("Bonjour", /*is_final=*/false)));
  EXPECT_EQ(u"French (auto-detected)", source_language_button->GetText());
}

// Empty transcriptions from an inactive stream, as well as empty or non-empty
// transcriptions from a closed inactive stream, must not replace the active
// model or hide the visible bubble.
TEST_F(CaptionBubbleTest,
       InactiveStreamEmptyTranscriptionDoesNotHijackActiveBubble) {
  FakeCaptionBubbleContext other_context;
  FakeCaptionBubbleContext closed_context;
  LiveCaptionBubbleSettings settings(&pref_service_);
  CaptionBubbleControllerViews controller(
      &settings, /*application_locale=*/std::string(),
      std::make_unique<TranslationViewWrapper>(&settings));
  base::HistogramTester histogram_tester;

  // Create and close `closed_context` while the bubble is still hidden so the
  // test does not exceed Fuchsia Flatland's queued Present() limit across
  // synchronous Show()/Hide() transitions.
  ASSERT_TRUE(controller.OnTranscription(
      /*rfh=*/nullptr, &closed_context,
      media::SpeechRecognitionResult("", /*is_final=*/false)));
  controller.CloseActiveModelForTesting();

  ASSERT_TRUE(controller.OnTranscription(
      /*rfh=*/nullptr, &context_,
      media::SpeechRecognitionResult("Primary", /*is_final=*/false)));
  ASSERT_TRUE(controller.IsWidgetVisibleForTesting());
  ASSERT_EQ("Primary", controller.GetBubbleLabelTextForTesting());

  EXPECT_TRUE(controller.OnTranscription(
      /*rfh=*/nullptr, &other_context,
      media::SpeechRecognitionResult("", /*is_final=*/false)));
  EXPECT_TRUE(controller.OnTranscription(
      /*rfh=*/nullptr, &other_context,
      media::SpeechRecognitionResult("", /*is_final=*/true)));
  EXPECT_TRUE(controller.IsWidgetVisibleForTesting());
  EXPECT_EQ("Primary", controller.GetBubbleLabelTextForTesting());

  EXPECT_FALSE(controller.OnTranscription(
      /*rfh=*/nullptr, &closed_context,
      media::SpeechRecognitionResult("", /*is_final=*/false)));
  EXPECT_FALSE(controller.OnTranscription(
      /*rfh=*/nullptr, &closed_context,
      media::SpeechRecognitionResult("Ignored", /*is_final=*/false)));
  EXPECT_TRUE(controller.IsWidgetVisibleForTesting());
  EXPECT_EQ("Primary", controller.GetBubbleLabelTextForTesting());
  histogram_tester.ExpectBucketCount("Accessibility.LiveCaption.Session2",
                                     SessionEvent::kStreamStarted, 1);
  histogram_tester.ExpectBucketCount("Accessibility.LiveCaption.Session2",
                                     SessionEvent::kStreamEnded, 0);
}

// A language identification event from a closed model must not activate it
// when there is currently no active model.
TEST_F(CaptionBubbleTest,
       ClosedModelLanguageIdDoesNotActivateWhenNoActiveModel) {
  FakeCaptionBubbleContext closed_context;
  FakeCaptionBubbleContext active_context;
  LiveCaptionBubbleSettings settings(&pref_service_);
  CaptionBubbleControllerViews controller(
      &settings, /*application_locale=*/"en-US",
      std::make_unique<TranslationViewWrapper>(&settings));
  views::MdTextButton* source_language_button =
      controller.GetCaptionBubbleForTesting()
          ->GetTranslationViewWrapperForTesting()
          ->GetSourceLanguageButtonForTesting();

  ASSERT_TRUE(controller.OnTranscription(
      /*rfh=*/nullptr, &closed_context,
      media::SpeechRecognitionResult("", /*is_final=*/false)));
  auto switch_event = media::mojom::LanguageIdentificationEvent::New();
  switch_event->language = "fr-FR";
  switch_event->asr_switch_result =
      media::mojom::AsrSwitchResult::kSwitchSucceeded;
  controller.OnLanguageIdentificationEvent(/*rfh=*/nullptr, &closed_context,
                                           switch_event);
  ASSERT_EQ(u"French (auto-detected)", source_language_button->GetText());
  controller.CloseActiveModelForTesting();

  // Activate and end another stream so `active_model_` is null while
  // `closed_context` remains closed in `controller`.
  ASSERT_TRUE(controller.OnTranscription(
      /*rfh=*/nullptr, &active_context,
      media::SpeechRecognitionResult("", /*is_final=*/false)));
  controller.OnAudioStreamEnd(/*rfh=*/nullptr, &active_context);
  ASSERT_EQ(u"English", source_language_button->GetText());

  controller.OnLanguageIdentificationEvent(/*rfh=*/nullptr, &closed_context,
                                           switch_event);
  EXPECT_EQ(u"English", source_language_button->GetText());
  EXPECT_FALSE(controller.IsWidgetVisibleForTesting());
}

// When the active model is closed, a language identification event or empty
// transcription from an open stream must replace it so detected language and
// download progress updates attach to the open stream.
TEST_F(CaptionBubbleTest,
       OpenStreamReplacesClosedActiveModelOnLanguageIdOrEmptyTranscription) {
  FakeCaptionBubbleContext second_context;
  FakeCaptionBubbleContext third_context;
  LiveCaptionBubbleSettings settings(&pref_service_);
  CaptionBubbleControllerViews controller(
      &settings, /*application_locale=*/"en-US",
      std::make_unique<TranslationViewWrapper>(&settings));
  views::MdTextButton* source_language_button =
      controller.GetCaptionBubbleForTesting()
          ->GetTranslationViewWrapperForTesting()
          ->GetSourceLanguageButtonForTesting();

  // Keep the bubble hidden while closing `context_` and `second_context` to
  // avoid extra synchronous Show()/Hide() transitions on Fuchsia Flatland.
  ASSERT_TRUE(controller.OnTranscription(
      /*rfh=*/nullptr, &context_,
      media::SpeechRecognitionResult("", /*is_final=*/false)));
  controller.CloseActiveModelForTesting();
  ASSERT_EQ(u"English", source_language_button->GetText());

  auto switch_event = media::mojom::LanguageIdentificationEvent::New();
  switch_event->language = "fr-FR";
  switch_event->asr_switch_result =
      media::mojom::AsrSwitchResult::kSwitchSucceeded;
  controller.OnLanguageIdentificationEvent(/*rfh=*/nullptr, &second_context,
                                           switch_event);
  EXPECT_EQ(u"French (auto-detected)", source_language_button->GetText());

  controller.CloseActiveModelForTesting();
  ASSERT_EQ(u"French (auto-detected)", source_language_button->GetText());
  ASSERT_TRUE(controller.OnTranscription(
      /*rfh=*/nullptr, &third_context,
      media::SpeechRecognitionResult("", /*is_final=*/false)));
  EXPECT_EQ(u"English", source_language_button->GetText());
  EXPECT_FALSE(controller.IsWidgetVisibleForTesting());

  // Confirm download progress attaches to the open replacement model and shows
  // the bubble (a single Show() transition).
  static_cast<speech::SodaInstaller::Observer*>(&controller)
      ->OnSodaProgress(speech::LanguageCode::kEnUs, 50);
  EXPECT_TRUE(controller.GetCaptionBubbleForTesting()
                  ->GetDownloadProgressLabelForTesting()
                  ->GetVisible());
  EXPECT_TRUE(controller.IsWidgetVisibleForTesting());
}

// Pressing Escape while the caption bubble is focused must not close or destroy
// the bubble. Regression test for b/595188435.
TEST_F(CaptionBubbleTest, EscapeKeyDoesNotCloseBubble) {
  pref_service_.SetBoolean(prefs::kLiveCaptionEnabled, true);
  AddLine("Caption text");
  ASSERT_TRUE(widget_->IsVisible());

  base::HistogramTester histogram_tester;
  widget_->Activate();
  for (int i = 0; i < 2; ++i) {
    ui::KeyEvent esc_event(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE,
                           ui::EF_NONE);
    widget_->OnKeyEvent(&esc_event);
    EXPECT_TRUE(esc_event.handled());
    EXPECT_FALSE(widget_->IsClosed());
    EXPECT_TRUE(widget_->IsVisible());
    EXPECT_FALSE(model_->IsClosed());
    EXPECT_TRUE(pref_service_.GetBoolean(prefs::kLiveCaptionEnabled));
  }
  histogram_tester.ExpectBucketCount("Accessibility.LiveCaption.Session2",
                                     SessionEvent::kCloseButtonClicked, 0);
}

// With Live Translate enabled, switching between models must update both the
// language labels and the visibility of the translation header views when the
// source language matches or differs from the target language.
TEST_F(CaptionBubbleTest, LiveTranslateHeaderFollowsModel) {
  TranslationViewWrapperBase* translation_view =
      bubble_->GetTranslationViewWrapperForTesting();
  views::MdTextButton* source_language_button =
      translation_view->GetSourceLanguageButtonForTesting();
  views::MdTextButton* target_language_button =
      translation_view->GetTargetLanguageButtonForTesting();
  views::View* translate_indicator =
      translation_view->GetTranslateIconAndTextForTesting();
  views::View* translate_arrow =
      translation_view->GetTranslateArrowIconForTesting();

  pref_service_.SetBoolean(prefs::kLiveTranslateEnabled, true);
  EXPECT_FALSE(source_language_button->GetVisible());
  EXPECT_FALSE(translate_indicator->GetVisible());
  EXPECT_FALSE(translate_arrow->GetVisible());
  EXPECT_TRUE(target_language_button->GetVisible());
  EXPECT_EQ(u"English", target_language_button->GetText());

  CaptionBubbleModel french_model(&context_, base::DoNothing());
  CaptionBubbleModel undetected_model(&context_, base::DoNothing());
  french_model.SetLanguage("fr-FR");

  // Switching to an auto-detected model whose language differs from the target
  // shows the full translation header.
  bubble_->SetModel(&french_model);
  EXPECT_TRUE(source_language_button->GetVisible());
  EXPECT_EQ(u"French (auto-detected)", source_language_button->GetText());
  EXPECT_TRUE(translate_indicator->GetVisible());
  EXPECT_TRUE(translate_arrow->GetVisible());
  EXPECT_TRUE(target_language_button->GetVisible());
  EXPECT_EQ(u"English", target_language_button->GetText());

  // Switching back to an undetected model matching the target hides the source
  // language and translation indicator again.
  bubble_->SetModel(&undetected_model);
  EXPECT_FALSE(source_language_button->GetVisible());
  EXPECT_FALSE(translate_indicator->GetVisible());
  EXPECT_FALSE(translate_arrow->GetVisible());
  EXPECT_TRUE(target_language_button->GetVisible());
  EXPECT_EQ(u"English", target_language_button->GetText());

  // When the Live Caption language differs from the target, an auto-detected
  // model matching the target shows "(auto-detected)" on the target button,
  // and switching back to an undetected model restores the full header.
  pref_service_.SetString(prefs::kLiveCaptionLanguageCode, "fr-FR");
  EXPECT_TRUE(source_language_button->GetVisible());
  EXPECT_EQ(u"French", source_language_button->GetText());
  EXPECT_TRUE(translate_indicator->GetVisible());
  EXPECT_TRUE(translate_arrow->GetVisible());
  EXPECT_EQ(u"English", target_language_button->GetText());

  CaptionBubbleModel english_model(&context_, base::DoNothing());
  bubble_->SetModel(&english_model);
  english_model.SetLanguage("en-US");
  EXPECT_FALSE(source_language_button->GetVisible());
  EXPECT_FALSE(translate_indicator->GetVisible());
  EXPECT_FALSE(translate_arrow->GetVisible());
  EXPECT_TRUE(target_language_button->GetVisible());
  EXPECT_EQ(u"English (auto-detected)", target_language_button->GetText());

  bubble_->SetModel(&undetected_model);
  EXPECT_TRUE(source_language_button->GetVisible());
  EXPECT_EQ(u"French", source_language_button->GetText());
  EXPECT_TRUE(translate_indicator->GetVisible());
  EXPECT_TRUE(translate_arrow->GetVisible());
  EXPECT_TRUE(target_language_button->GetVisible());
  EXPECT_EQ(u"English", target_language_button->GetText());

  bubble_->SetModel(&english_model);
  EXPECT_FALSE(source_language_button->GetVisible());
  EXPECT_FALSE(translate_indicator->GetVisible());
  EXPECT_FALSE(translate_arrow->GetVisible());
  EXPECT_TRUE(target_language_button->GetVisible());
  EXPECT_EQ(u"English (auto-detected)", target_language_button->GetText());
}

// With scrolling enabled, a long transcript shows a vertical scroll bar that
// auto-scrolls at the bottom, pauses when scrolled up (showing a laid-out Jump
// to bottom button), and resumes auto-scrolling when returning to the bottom.
TEST_F(CaptionBubbleTest, ScrollsLongText) {
  views::ScrollView* scroll_view = bubble_->GetScrollViewForTesting();
  ASSERT_TRUE(scroll_view);
  if (scroll_view->contents()->layer()) {
    EXPECT_TRUE(
        scroll_view->contents()->layer()->main_side_scrolling_enabled());
  }
  views::ScrollBar* scroll_bar = scroll_view->vertical_scroll_bar();
  ASSERT_TRUE(scroll_bar);
  EXPECT_EQ(scroll_bar->GetOrientation(),
            views::ScrollBar::Orientation::kVertical);
  views::MdTextButton* jump_to_bottom =
      bubble_->GetJumpToBottomButtonForTesting();
  ASSERT_TRUE(jump_to_bottom);

  AddOverflowingLines();

  EXPECT_TRUE(scroll_bar->GetVisible());
  EXPECT_EQ(scroll_bar->GetMaxPosition(), scroll_view->CurrentOffset().y());
  EXPECT_FALSE(jump_to_bottom->GetVisible());

  // Touchpad scroll up pauses auto-scrolling and lays out Jump to bottom with
  // non-empty bounds immediately.
  gfx::Point scroll_point = scroll_view->GetLocalBounds().CenterPoint();
  views::View::ConvertPointToTarget(scroll_view, widget_->GetRootView(),
                                    &scroll_point);
  const gfx::PointF scroll_point_f(scroll_point);
  ui::ScrollEvent fling_cancel(ui::EventType::kScrollFlingCancel,
                               scroll_point_f, scroll_point_f,
                               ui::EventTimeForNow(), ui::EF_NONE, 0, 0, 0, 0,
                               /*finger_count=*/2);
  widget_->OnScrollEvent(&fling_cancel);
  ui::ScrollEvent scroll_up(ui::EventType::kScroll, scroll_point_f,
                            scroll_point_f, ui::EventTimeForNow(), ui::EF_NONE,
                            0, 24, 0, 24, /*finger_count=*/2);
  widget_->OnScrollEvent(&scroll_up);
  views::test::RunScheduledLayout(widget_);
  EXPECT_TRUE(scroll_view->is_scrolling());
  EXPECT_LT(scroll_view->CurrentOffset().y(), scroll_bar->GetMaxPosition());
  EXPECT_TRUE(jump_to_bottom->GetVisible());
  EXPECT_FALSE(jump_to_bottom->bounds().IsEmpty());
  EXPECT_EQ(gfx::Size(kMaxWidthDip, kNumLinesExpanded * kLineHeightDip +
                                        2 * bubble_->GetCloseButtonForTesting()
                                                ->GetPreferredSize({})
                                                .height()),
            bubble_->GetPreferredSize({}));
  EXPECT_EQ(bubble_->GetHeaderForTesting()->GetBoundsInScreen().bottom(),
            scroll_view->GetBoundsInScreen().y());
  EXPECT_EQ(scroll_view->GetBoundsInScreen().bottom(),
            jump_to_bottom->GetBoundsInScreen().y());
  EXPECT_LE(jump_to_bottom->GetBoundsInScreen().bottom(),
            bubble_->GetBoundsInScreen().bottom());

  // Clicking Jump to bottom scrolls to the end and resumes auto-scrolling as
  // new words arrive.
  views::test::ButtonTestApi(jump_to_bottom)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(),
                                  ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON));
  views::test::RunScheduledLayout(widget_);
  EXPECT_EQ(scroll_bar->GetMaxPosition(), scroll_view->CurrentOffset().y());
  EXPECT_FALSE(jump_to_bottom->GetVisible());

  for (int i = 64; i < 80; ++i) {
    AddLine(base::StringPrintf("ABCDEF %d ", i));
  }
  views::test::RunScheduledLayout(widget_);
  EXPECT_EQ(scroll_bar->GetMaxPosition(), scroll_view->CurrentOffset().y());
  EXPECT_FALSE(jump_to_bottom->GetVisible());

  EXPECT_TRUE(
      scroll_bar->ScrollByAmount(views::ScrollBar::ScrollAmount::kStart));
  EXPECT_TRUE(jump_to_bottom->GetVisible());
  EXPECT_TRUE(scroll_bar->ScrollByAmount(views::ScrollBar::ScrollAmount::kEnd));
  EXPECT_FALSE(jump_to_bottom->GetVisible());

  // Verify rendered trailing fade gradient pixels in CaptionBubbleLabel and
  // scrollbar thumb contrast over the bubble background.
  views::Label* label = bubble_->GetLabelForTesting();
  ASSERT_TRUE(label);
  const int line_height = label->GetLineHeight();
  auto get_line_max_alpha = [&](int y_start, int y_end) {
    SkBitmap bitmap;
    {
      ui::CanvasPainter painter(&bitmap, label->size(), 1.0f,
                                SK_ColorTRANSPARENT,
                                /*is_pixel_canvas=*/true);
      label->Paint(views::PaintInfo::CreateRootPaintInfo(painter.context(),
                                                         label->size()));
    }
    uint32_t max_alpha = 0;
    for (int y = std::max(0, y_start); y < std::min(bitmap.height(), y_end);
         ++y) {
      for (int x = 0; x < bitmap.width(); ++x) {
        max_alpha = std::max(max_alpha, SkColorGetA(bitmap.getColor(x, y)));
      }
    }
    return max_alpha;
  };

  // At bottom (unpaused): bottom visible line is opaque.
  EXPECT_EQ(nullptr, scroll_view->layer());
  gfx::Rect vis_rect = scroll_view->GetVisibleRect();
  EXPECT_GE(
      get_line_max_alpha(vis_rect.bottom() - line_height, vis_rect.bottom()),
      250u);

  // Scrolled to top (paused): top 6.5 visible lines remain opaque while the
  // bottom 1.5 lines (lower half of line 7 and line 8) fade out smoothly to the
  // viewport bottom without slicing off line 8's baseline/descenders.
  EXPECT_TRUE(
      scroll_bar->ScrollByAmount(views::ScrollBar::ScrollAmount::kStart));
  views::test::RunScheduledLayout(widget_);
  vis_rect = scroll_view->GetVisibleRect();
  EXPECT_GE(get_line_max_alpha(vis_rect.bottom() - 3 * line_height,
                               vis_rect.bottom() - 2 * line_height),
            250u);
  EXPECT_GE(
      get_line_max_alpha(vis_rect.bottom() - 2 * line_height,
                         vis_rect.bottom() - line_height - line_height / 2),
      250u);
  const uint32_t line_7_lower_alpha =
      get_line_max_alpha(vis_rect.bottom() - line_height - line_height / 3,
                         vis_rect.bottom() - line_height);
  const uint32_t line_8_alpha =
      get_line_max_alpha(vis_rect.bottom() - line_height, vis_rect.bottom());
  const uint32_t line_8_bottom_alpha = get_line_max_alpha(
      vis_rect.bottom() - line_height / 3, vis_rect.bottom());
  EXPECT_LT(line_7_lower_alpha, 250u);
  EXPECT_GT(line_7_lower_alpha, 160u);
  EXPECT_LT(line_8_alpha, line_7_lower_alpha);
  EXPECT_GT(line_8_alpha, 64u);
  EXPECT_GT(line_8_bottom_alpha, 0u);
  EXPECT_LT(line_8_bottom_alpha, 96u);

  // Scrolled to a non-zero offset: verify the fade region tracks the scroll
  // viewport (`GetVisibleRect()`) rather than fixed label-top coordinates.
  scroll_view->ScrollToOffset(gfx::PointF(0, line_height / 2));
  views::test::RunScheduledLayout(widget_);
  vis_rect = scroll_view->GetVisibleRect();
  EXPECT_GE(get_line_max_alpha(vis_rect.bottom() - 3 * line_height,
                               vis_rect.bottom() - 2 * line_height),
            250u);
  EXPECT_LT(get_line_max_alpha(vis_rect.bottom() - line_height / 4,
                               vis_rect.bottom()),
            64u);

  // Scrollbar thumb renders with subtle grey contrast (clearly visible against
  // the dark bubble background and not overly bright), enforces minimum thumb
  // dimensions for long transcripts, and respects custom CaptionStyle
  // text_color.
  for (int i = 80; i < 360; ++i) {
    AddLine(base::StringPrintf("ABCDEF %d ", i));
  }
  views::test::RunScheduledLayout(widget_);
  ASSERT_FALSE(scroll_bar->children().empty());
  views::View* thumb = scroll_bar->children()[0];
  EXPECT_EQ(kScrollbarThumbThicknessDip, scroll_bar->GetThickness());
  EXPECT_EQ(kScrollbarThumbThicknessDip, thumb->width());
  EXPECT_EQ(kScrollbarThumbMinLengthDip, thumb->GetPreferredSize({}).height());
  EXPECT_EQ(kScrollbarThumbMinLengthDip, thumb->height());
  const SkColor bg_color = SkColorSetA(
      bubble_->background_color().ResolveToSkColor(bubble_->GetColorProvider()),
      SK_AlphaOPAQUE);
  auto get_thumb_color = [&]() {
    SkBitmap sb_bitmap;
    {
      ui::CanvasPainter painter(&sb_bitmap, scroll_bar->size(), 1.0f, bg_color,
                                /*is_pixel_canvas=*/true);
      scroll_bar->Paint(views::PaintInfo::CreateRootPaintInfo(
          painter.context(), scroll_bar->size()));
    }
    const gfx::Point thumb_center = thumb->bounds().CenterPoint();
    return sb_bitmap.getColor(thumb_center.x(), thumb_center.y());
  };
  const SkColor thumb_color = get_thumb_color();
  EXPECT_GE(color_utils::GetContrastRatio(thumb_color, bg_color),
            color_utils::kMinimumVisibleContrastRatio);

  {
    gfx::Point thumb_point = thumb->GetLocalBounds().CenterPoint();
    views::View::ConvertPointToTarget(thumb, widget_->GetRootView(),
                                      &thumb_point);
    ui::MouseEvent mouse_move(ui::EventType::kMouseMoved, thumb_point,
                              thumb_point, ui::EventTimeForNow(), ui::EF_NONE,
                              ui::EF_NONE);
    widget_->OnMouseEvent(&mouse_move);
    const SkColor hovered_thumb_color = get_thumb_color();
    EXPECT_GT(color_utils::GetContrastRatio(hovered_thumb_color, bg_color),
              color_utils::GetContrastRatio(thumb_color, bg_color));
    ui::MouseEvent mouse_exit(ui::EventType::kMouseExited, gfx::Point(),
                              gfx::Point(), ui::EventTimeForNow(), ui::EF_NONE,
                              ui::EF_NONE);
    widget_->OnMouseEvent(&mouse_exit);
  }

  ui::CaptionStyle caption_style;
  caption_style.text_color = "rgba(0, 255, 0, 1)";
  bubble_->UpdateCaptionStyle(caption_style);
  const SkColor styled_thumb_color = get_thumb_color();
  EXPECT_GT(SkColorGetG(styled_thumb_color), SkColorGetR(styled_thumb_color));

  // Entering the bubble from the right side into the compact frame margin
  // immediately adjacent to the scrollbar (inside BubbleFrameView's contents
  // bounds, outside CaptionBubble's inset local bounds) must reveal the
  // scrollbar when at the bottom, and moving back outside must hide it.
  EXPECT_TRUE(scroll_bar->ScrollByAmount(views::ScrollBar::ScrollAmount::kEnd));
  views::test::RunScheduledLayout(widget_);
  EXPECT_FALSE(jump_to_bottom->GetVisible());

  views::BubbleFrameView* frame_view = bubble_->GetBubbleFrameView();
  ASSERT_TRUE(frame_view);
  gfx::Rect frame_contents_in_screen = frame_view->GetContentsBounds();
  views::View::ConvertRectToScreen(frame_view, &frame_contents_in_screen);
  const gfx::Rect bubble_bounds_in_screen = bubble_->GetBoundsInScreen();
  const gfx::Point right_margin_point(
      frame_contents_in_screen.right() - 2,
      frame_contents_in_screen.CenterPoint().y());
  ASSERT_TRUE(frame_contents_in_screen.Contains(right_margin_point));
  ASSERT_FALSE(bubble_bounds_in_screen.Contains(right_margin_point));

#if !BUILDFLAG(IS_FUCHSIA)
  // FlatlandWindow::SetBoundsInDIP does not update Aura Window bounds in unit
  // tests, so EventGenerator cannot hit-test widget_->GetNativeWindow() on
  // Fuchsia.
  const gfx::Point outside_right_point(
      frame_contents_in_screen.right() + 20,
      frame_contents_in_screen.CenterPoint().y());
  ui::test::EventGenerator generator(views::GetRootWindow(widget_),
                                     widget_->GetNativeWindow());
  generator.set_target(ui::test::EventGenerator::Target::APPLICATION);
  task_environment()->FastForwardBy(base::Milliseconds(200));
  bubble_->UpdateControlsVisibility(false);
  task_environment()->FastForwardBy(base::Milliseconds(200));
  EXPECT_EQ(0.0f, scroll_bar->layer()->opacity());

  generator.MoveMouseTo(right_margin_point);
  task_environment()->FastForwardBy(base::Milliseconds(200));
  EXPECT_EQ(1.0f, scroll_bar->layer()->opacity());

  generator.MoveMouseTo(outside_right_point);
  task_environment()->FastForwardBy(base::Milliseconds(200));
  EXPECT_EQ(0.0f, scroll_bar->layer()->opacity());

  generator.set_current_screen_location(right_margin_point);
  generator.SendMouseEnter();
  task_environment()->FastForwardBy(base::Milliseconds(200));
  EXPECT_EQ(1.0f, scroll_bar->layer()->opacity());
#endif
}

TEST_F(CaptionBubbleTest, KeyboardScrollingWithoutFocus) {
  views::ScrollView* scroll_view = bubble_->GetScrollViewForTesting();
  ASSERT_TRUE(scroll_view);
  views::ScrollBar* scroll_bar = scroll_view->vertical_scroll_bar();
  ASSERT_TRUE(scroll_bar);
  views::MdTextButton* jump_to_bottom =
      bubble_->GetJumpToBottomButtonForTesting();
  ASSERT_TRUE(jump_to_bottom);

  // When text does not overflow (scrollbar not visible), scroll accelerators
  // must not consume navigation keys.
  AddLine("Short caption.");
  views::test::RunScheduledLayout(widget_);
  ASSERT_FALSE(scroll_bar->GetVisible());
  // Simulate macOS Full Keyboard Access OFF (`keyboard_accessible == false`)
  // and no focused child view (`GetFocusedView() == nullptr`).
  widget_->Activate();
  widget_->GetFocusManager()->SetKeyboardAccessible(false);
  widget_->GetFocusManager()->ClearFocus();
  {
    ui::KeyEvent up_event(ui::EventType::kKeyPressed, ui::VKEY_UP, ui::EF_NONE);
    widget_->OnKeyEvent(&up_event);
    EXPECT_FALSE(up_event.handled());
  }

  AddOverflowingLines();
  const int max_pos = scroll_bar->GetMaxPosition();
  ASSERT_GT(max_pos, 0);
  ASSERT_EQ(max_pos, scroll_view->CurrentOffset().y());
  ASSERT_EQ(nullptr, widget_->GetFocusManager()->GetFocusedView());

  auto dispatch_key = [&](ui::KeyboardCode key_code, int flags = ui::EF_NONE) {
    ui::KeyEvent event(ui::EventType::kKeyPressed, key_code, flags);
    widget_->OnKeyEvent(&event);
    views::test::RunScheduledLayout(widget_);
    return event.handled();
  };

  const int line_height = bubble_->GetLabelForTesting()->GetLineHeight();
  EXPECT_TRUE(dispatch_key(ui::VKEY_UP));
  EXPECT_EQ(max_pos - line_height, scroll_view->CurrentOffset().y());
  EXPECT_TRUE(jump_to_bottom->GetVisible());
  EXPECT_EQ(nullptr, widget_->GetFocusManager()->GetFocusedView());

  // Repeated key events (`EF_IS_REPEAT`) continue scrolling.
  EXPECT_TRUE(dispatch_key(ui::VKEY_UP, ui::EF_IS_REPEAT));
  EXPECT_EQ(max_pos - 2 * line_height, scroll_view->CurrentOffset().y());

  EXPECT_TRUE(dispatch_key(ui::VKEY_HOME));
  EXPECT_EQ(0, scroll_view->CurrentOffset().y());

  EXPECT_TRUE(dispatch_key(ui::VKEY_DOWN));
  EXPECT_EQ(line_height, scroll_view->CurrentOffset().y());

  EXPECT_TRUE(dispatch_key(ui::VKEY_END));
  EXPECT_EQ(max_pos, scroll_view->CurrentOffset().y());
  EXPECT_FALSE(jump_to_bottom->GetVisible());

  EXPECT_TRUE(dispatch_key(ui::VKEY_PRIOR));
  EXPECT_LT(scroll_view->CurrentOffset().y(), max_pos);
  EXPECT_TRUE(dispatch_key(ui::VKEY_NEXT));
  EXPECT_EQ(max_pos, scroll_view->CurrentOffset().y());

  // Modified keys must not be swallowed by scroll accelerators.
  EXPECT_FALSE(dispatch_key(ui::VKEY_UP, ui::EF_CONTROL_DOWN));
  EXPECT_EQ(max_pos, scroll_view->CurrentOffset().y());
}

TEST_F(CaptionBubbleTest, KeyboardScrollingWithFocusedButtonNoDoubleScroll) {
  views::ScrollView* scroll_view = bubble_->GetScrollViewForTesting();
  ASSERT_TRUE(scroll_view);
  views::ScrollBar* scroll_bar = scroll_view->vertical_scroll_bar();
  ASSERT_TRUE(scroll_bar);

  AddOverflowingLines();
  const int max_pos = scroll_bar->GetMaxPosition();
  ASSERT_GT(max_pos, 0);

  widget_->Activate();
  widget_->GetFocusManager()->SetKeyboardAccessible(true);
  bubble_->GetCloseButtonForTesting()->RequestFocus();
  ASSERT_TRUE(bubble_->GetCloseButtonForTesting()->HasFocus());

  const int line_height = bubble_->GetLabelForTesting()->GetLineHeight();
  ui::KeyEvent up_event(ui::EventType::kKeyPressed, ui::VKEY_UP, ui::EF_NONE);
  widget_->OnKeyEvent(&up_event);
  views::test::RunScheduledLayout(widget_);
  EXPECT_TRUE(up_event.handled());
  EXPECT_EQ(max_pos - line_height, scroll_view->CurrentOffset().y());
}

class CaptionBubbleTruncationTest : public CaptionBubbleTest {
 protected:
  CaptionBubbleTruncationTest()
      : CaptionBubbleTest({{"live_caption_scrollable_max_lines", "30"}}) {}
};

TEST_F(CaptionBubbleTruncationTest,
       TruncatesMultibyteUtf8AndPreservesScrollAnchor) {
  ASSERT_EQ(30u, media::kLiveCaptionScrollableMaxLines.Get());
  views::ScrollView* scroll_view = bubble_->GetScrollViewForTesting();
  ASSERT_TRUE(scroll_view);
  views::MdTextButton* jump_to_bottom =
      bubble_->GetJumpToBottomButtonForTesting();
  ASSERT_TRUE(jump_to_bottom);
  const int line_height = bubble_->GetLabelForTesting()->GetLineHeight();

  // Fill with pure 3-byte UTF-8 Japanese text up to just below the configured
  // line buffer limit.
  std::string cjk_chunk;
  for (int i = 0; i < 20; ++i) {
    cjk_chunk += "日本語";
  }
  for (int i = 0;
       i < 100 && bubble_->GetLabelForTesting()
                          ->GetViewAccessibility()
                          .virtual_children()
                          .size() <
                      media::kLiveCaptionScrollableMaxLines.Get() - size_t{2};
       ++i) {
    AddLine(cjk_chunk);
  }
  SyncWidgetSizeAndLayout();

  // Pause auto-scroll above the bottom before triggering truncation.
  const int max_pos_before_trunc =
      scroll_view->vertical_scroll_bar()->GetMaxPosition();
  ASSERT_GT(max_pos_before_trunc, 2 * line_height);
  scroll_view->ScrollToOffset(
      gfx::PointF(0, max_pos_before_trunc - 2 * line_height));
  views::test::RunScheduledLayout(widget_);
  ASSERT_TRUE(jump_to_bottom->GetVisible());

  // Continue committing pure multi-byte CJK past the buffer limit and verify
  // valid UTF-8, absence of replacement chars, bounded line count, and
  // preserved scroll anchoring while paused.
  bool checked_scroll_anchor = false;
  for (int i = 0; i < 5; ++i) {
    const float offset_before = scroll_view->CurrentOffset().y();
    const int height_before =
        bubble_->GetLabelForTesting()->GetPreferredSize({}).height();
    AddLine(cjk_chunk);
    views::test::RunScheduledLayout(widget_);
    EXPECT_TRUE(base::IsStringUTF8(model_->GetFullText()));
    EXPECT_EQ(std::u16string::npos,
              bubble_->GetLabelForTesting()->GetText().find(u'\uFFFD'));
    EXPECT_LE(bubble_->GetLabelForTesting()
                  ->GetViewAccessibility()
                  .virtual_children()
                  .size(),
              media::kLiveCaptionScrollableMaxLines.Get());
    EXPECT_TRUE(jump_to_bottom->GetVisible());
    const int height_after =
        bubble_->GetLabelForTesting()->GetPreferredSize({}).height();
    if (height_after == height_before) {
      // Truncated by the exact height of the newly committed lines: viewport
      // must shift up rather than staying unanchored.
      EXPECT_LT(scroll_view->CurrentOffset().y(), offset_before);
      checked_scroll_anchor = true;
    }
  }
  EXPECT_TRUE(checked_scroll_anchor);
}

class CaptionBubbleCollapsedTest : public CaptionBubbleTest {
 protected:
  bool InitialExpandedState() const override { return false; }
};

TEST_F(CaptionBubbleCollapsedTest, FractionalScaleNoSpuriousOverflow) {
  views::ScrollView* scroll_view = bubble_->GetScrollViewForTesting();
  ASSERT_TRUE(scroll_view);
  views::ScrollBar* scroll_bar = scroll_view->vertical_scroll_bar();
  ASSERT_TRUE(scroll_bar);

  AddLine("One line.");
  for (const char* scale :
       {"80%", "100%", "110%", "120%", "130%", "160%", "180%"}) {
    SCOPED_TRACE(scale);
    ui::CaptionStyle style;
    style.text_size = scale;
    bubble_->UpdateCaptionStyle(style);
    views::test::RunScheduledLayout(widget_);
    EXPECT_FALSE(scroll_bar->GetVisible());
    EXPECT_EQ(0, scroll_bar->GetMaxPosition());
  }
}

#if !BUILDFLAG(IS_FUCHSIA)
// FlatlandWindow::SetBoundsInDIP does not update Aura Window bounds in unit
// tests.
TEST_F(CaptionBubbleCollapsedTest, ExpandNearBottomShiftsUpIntoWorkArea) {
  AddLine("Caption line.");
  SyncWidgetSizeAndLayout();

  const gfx::Rect work_area = widget_->GetWorkAreaBoundsInScreen();
  ASSERT_FALSE(work_area.IsEmpty());

  gfx::Rect collapsed_bounds = widget_->GetWindowBoundsInScreen();
  collapsed_bounds.set_origin(
      {work_area.x() + kMinAnchorMarginDip,
       work_area.bottom() - kMinAnchorMarginDip - collapsed_bounds.height()});
  widget_->SetBounds(collapsed_bounds);
  collapsed_bounds = widget_->GetWindowBoundsInScreen();
  ASSERT_EQ(collapsed_bounds.bottom(),
            work_area.bottom() - kMinAnchorMarginDip);

  views::Button* expand_button = bubble_->GetExpandButtonForTesting();
  ASSERT_TRUE(expand_button);
  views::test::ButtonTestApi(expand_button)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(),
                                  ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON));
  views::test::RunScheduledLayout(widget_);

  const gfx::Rect expanded_bounds = widget_->GetWindowBoundsInScreen();
  EXPECT_GT(expanded_bounds.height(), collapsed_bounds.height());
  ASSERT_GE(work_area.height(), expanded_bounds.height() + kMinAnchorMarginDip);
  EXPECT_LT(expanded_bounds.y(), collapsed_bounds.y());
  EXPECT_EQ(expanded_bounds.bottom(), work_area.bottom() - kMinAnchorMarginDip);
  EXPECT_EQ(expanded_bounds.x(), collapsed_bounds.x());
  EXPECT_EQ(expanded_bounds.width(), collapsed_bounds.width());
}

TEST_F(CaptionBubbleCollapsedTest, ExpandWithRoomBelowKeepsOrigin) {
  AddLine("Caption line.");
  SyncWidgetSizeAndLayout();

  const gfx::Rect work_area = widget_->GetWorkAreaBoundsInScreen();
  ASSERT_FALSE(work_area.IsEmpty());

  gfx::Rect collapsed_bounds = widget_->GetWindowBoundsInScreen();
  const gfx::Point expected_origin(work_area.x() + kMinAnchorMarginDip,
                                   work_area.y() + kMinAnchorMarginDip);
  collapsed_bounds.set_origin(expected_origin);
  widget_->SetBounds(collapsed_bounds);
  collapsed_bounds = widget_->GetWindowBoundsInScreen();
  ASSERT_EQ(collapsed_bounds.origin(), expected_origin);

  views::Button* expand_button = bubble_->GetExpandButtonForTesting();
  ASSERT_TRUE(expand_button);
  views::test::ButtonTestApi(expand_button)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(),
                                  ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON));
  views::test::RunScheduledLayout(widget_);

  const gfx::Rect expanded_bounds = widget_->GetWindowBoundsInScreen();
  ASSERT_LE(collapsed_bounds.y() + expanded_bounds.height(),
            work_area.bottom() - kMinAnchorMarginDip);
  EXPECT_GT(expanded_bounds.height(), collapsed_bounds.height());
  EXPECT_EQ(expanded_bounds.origin(), collapsed_bounds.origin());
  EXPECT_EQ(expanded_bounds.width(), collapsed_bounds.width());
}

// TODO(crbug.com/601687392): Reenable flaky test.
TEST_F(CaptionBubbleCollapsedTest,
       DISABLED_ExpandTallerThanWorkAreaClampsToWorkAreaTop) {
  const gfx::Rect work_area = widget_->GetWorkAreaBoundsInScreen();
  ASSERT_FALSE(work_area.IsEmpty());

  ui::CaptionStyle caption_style;
  const int text_scale_percent =
      100 * (work_area.height() / (kNumLinesExpanded * kLineHeightDip) + 1);
  caption_style.text_size = base::StringPrintf("%d%%", text_scale_percent);
  bubble_->UpdateCaptionStyle(caption_style);

  AddLine("Caption line.");
  SyncWidgetSizeAndLayout();

  gfx::Rect collapsed_bounds = widget_->GetWindowBoundsInScreen();
  collapsed_bounds.set_origin({work_area.x() + kMinAnchorMarginDip,
                               work_area.y() + kMinAnchorMarginDip});
  widget_->SetBounds(collapsed_bounds);
  collapsed_bounds = widget_->GetWindowBoundsInScreen();
  ASSERT_GT(collapsed_bounds.y(), work_area.y());

  views::Button* expand_button = bubble_->GetExpandButtonForTesting();
  ASSERT_TRUE(expand_button);
  views::test::ButtonTestApi(expand_button)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(),
                                  ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON));
  views::test::RunScheduledLayout(widget_);

  ASSERT_GT(bubble_->GetDesiredWidgetBounds().height() + kMinAnchorMarginDip,
            work_area.height());
  // Only check origin because platforms such as Windows can clamp oversized
  // window dimensions to the maximum track size.
  const gfx::Rect expanded_bounds = widget_->GetWindowBoundsInScreen();
  EXPECT_EQ(expanded_bounds.y(), work_area.y());
  EXPECT_EQ(expanded_bounds.x(), collapsed_bounds.x());
}

TEST_F(CaptionBubbleCollapsedTest,
       ExpandDelegatesToContextWhenShouldAdjustPositionOnExpand) {
  class AdjustOnExpandSettings : public LiveCaptionBubbleSettings {
   public:
    using LiveCaptionBubbleSettings::LiveCaptionBubbleSettings;
    bool ShouldAdjustPositionOnExpand() override { return true; }
  };

  class RecordingCaptionBubbleContext : public FakeCaptionBubbleContext {
   public:
    void set_bounds(const gfx::Rect& bounds) { bounds_ = bounds; }
    int get_bounds_count() const { return get_bounds_count_; }

    void GetBounds(GetBoundsCallback callback) const override {
      ++get_bounds_count_;
      std::move(callback).Run(bounds_);
    }

   private:
    gfx::Rect bounds_{0, 0, 800, 600};
    mutable int get_bounds_count_ = 0;
  };

  RecordingCaptionBubbleContext adjust_context;
  AdjustOnExpandSettings settings(&pref_service_);
  settings.SetLiveCaptionBubbleExpanded(false);
  CaptionBubbleControllerViews controller(
      &settings, /*application_locale=*/std::string(),
      std::make_unique<TranslationViewWrapper>(&settings));

  ASSERT_TRUE(controller.OnTranscription(
      /*rfh=*/nullptr, &adjust_context,
      media::SpeechRecognitionResult("Caption line.", /*is_final=*/false)));
  CaptionBubble* bubble = controller.GetCaptionBubbleForTesting();
  views::Widget* widget = controller.GetCaptionWidgetForTesting();
  ASSERT_TRUE(bubble);
  ASSERT_TRUE(widget);
  ASSERT_TRUE(widget->IsVisible());
  views::test::RunScheduledLayout(widget);

  const gfx::Rect work_area = widget->GetWorkAreaBoundsInScreen();
  ASSERT_FALSE(work_area.IsEmpty());
  // Place the context rect strictly inside the work area so AdjustPosition()
  // differs from work-area clamping on both axes.
  const gfx::Rect context_rect(work_area.x() + 40, work_area.y() + 10,
                               work_area.width() - 40,
                               work_area.height() - 120);
  gfx::Rect inset_rect = context_rect;
  inset_rect.Inset(gfx::Insets(kMinAnchorMarginDip));
  adjust_context.set_bounds(context_rect);

  gfx::Rect collapsed_bounds = widget->GetWindowBoundsInScreen();
  collapsed_bounds.set_origin(
      {work_area.x() + kMinAnchorMarginDip,
       inset_rect.bottom() - collapsed_bounds.height()});
  widget->SetBounds(collapsed_bounds);
  collapsed_bounds = widget->GetWindowBoundsInScreen();
  ASSERT_LT(collapsed_bounds.x(), inset_rect.x());
  ASSERT_EQ(collapsed_bounds.bottom(), inset_rect.bottom());

  const int calls_before_expand = adjust_context.get_bounds_count();
  ASSERT_GE(calls_before_expand, 1);

  views::Button* expand_button = bubble->GetExpandButtonForTesting();
  ASSERT_TRUE(expand_button);
  views::test::ButtonTestApi(expand_button)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(),
                                  ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON));
  views::test::RunScheduledLayout(widget);

  const gfx::Rect expanded_bounds = widget->GetWindowBoundsInScreen();
  EXPECT_EQ(adjust_context.get_bounds_count(), calls_before_expand + 1);
  EXPECT_GT(expanded_bounds.height(), collapsed_bounds.height());
  ASSERT_GE(inset_rect.width(), expanded_bounds.width());
  ASSERT_GE(inset_rect.height(), expanded_bounds.height());
  EXPECT_EQ(expanded_bounds.x(), inset_rect.x());
  EXPECT_EQ(expanded_bounds.bottom(), inset_rect.bottom());
}
#endif

TEST_F(CaptionBubbleTest, FractionalScaleExpandedExactHeight) {
  views::ScrollView* scroll_view = bubble_->GetScrollViewForTesting();
  ASSERT_TRUE(scroll_view);
  const std::string filler(60, 'a');
  for (int i = 0; i < 16; ++i) {
    AddLine(base::StringPrintf("Expanded line %d %s ", i, filler.c_str()));
  }
  ui::CaptionStyle style;
  style.text_size = "120%";
  bubble_->UpdateCaptionStyle(style);
  views::test::RunScheduledLayout(widget_);
  EXPECT_EQ(8 * static_cast<int>(kLineHeightDip * 1.2), scroll_view->height());
}

TEST_F(CaptionBubbleTest, AccessibleScrollToMakeVisibleScrollsVirtualLine) {
  views::ScrollView* scroll_view = bubble_->GetScrollViewForTesting();
  ASSERT_TRUE(scroll_view);
  views::Label* label = bubble_->GetLabelForTesting();
  ASSERT_TRUE(label);

  AddOverflowingLines("Accessible virtual line");
  ASSERT_GT(scroll_view->CurrentOffset().y(), 0);

  // Focus-triggered full-bounds ScrollRectToVisible must still be ignored so
  // it does not jump back to the top.
  const float offset_before_full = scroll_view->CurrentOffset().y();
  label->ScrollRectToVisible(label->GetLocalBounds());
  EXPECT_EQ(offset_before_full, scroll_view->CurrentOffset().y());

  // Line-targeted kScrollToMakeVisible on virtual child 0 must scroll line 0
  // into view and pause auto-scroll.
  const auto& ax_lines = label->GetViewAccessibility().virtual_children();
  ASSERT_FALSE(ax_lines.empty());
  ui::AXActionData action_data;
  action_data.action = ax::mojom::Action::kScrollToMakeVisible;
  EXPECT_TRUE(ax_lines.front()->HandleAccessibleAction(action_data));
  views::test::RunScheduledLayout(widget_);
  EXPECT_EQ(0, scroll_view->CurrentOffset().y());
  EXPECT_TRUE(bubble_->GetJumpToBottomButtonForTesting()->GetVisible());
}

TEST_F(CaptionBubbleTest, ScrollInteractionHistogramManualScroll) {
  views::ScrollView* scroll_view = bubble_->GetScrollViewForTesting();
  ASSERT_TRUE(scroll_view);
  views::ScrollBar* scroll_bar = scroll_view->vertical_scroll_bar();
  ASSERT_TRUE(scroll_bar);

  base::HistogramTester histogram_tester;
  AddOverflowingLines("Histogram scroll line");

  // Auto-scrolling while tailing live captions must not emit interactions.
  histogram_tester.ExpectTotalCount(
      "Accessibility.LiveCaption.ScrollInteraction", 0);

  const int max_pos = scroll_bar->GetMaxPosition();
  const int line_height = bubble_->GetLabelForTesting()->GetLineHeight();
  ASSERT_GT(max_pos, 2 * line_height);

  // Scrolling away from the bottom records `kScrolledAwayFromBottom` once.
  scroll_view->ScrollToOffset(gfx::PointF(0, max_pos - line_height));
  views::test::RunScheduledLayout(widget_);
  histogram_tester.ExpectBucketCount(
      "Accessibility.LiveCaption.ScrollInteraction",
      ScrollInteraction::kScrolledAwayFromBottom, 1);

  // Scrolling further up while already paused must not duplicate the sample.
  scroll_view->ScrollToOffset(gfx::PointF(0, max_pos - 2 * line_height));
  views::test::RunScheduledLayout(widget_);
  histogram_tester.ExpectBucketCount(
      "Accessibility.LiveCaption.ScrollInteraction",
      ScrollInteraction::kScrolledAwayFromBottom, 1);

  // Manually scrolling back to the bottom records `kReturnedToBottomByScroll`.
  scroll_view->ScrollToOffset(gfx::PointF(0, max_pos));
  views::test::RunScheduledLayout(widget_);
  histogram_tester.ExpectBucketCount(
      "Accessibility.LiveCaption.ScrollInteraction",
      ScrollInteraction::kReturnedToBottomByScroll, 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.LiveCaption.ScrollInteraction", 2);
}

TEST_F(CaptionBubbleTest, ScrollInteractionHistogramJumpToBottom) {
  views::ScrollView* scroll_view = bubble_->GetScrollViewForTesting();
  ASSERT_TRUE(scroll_view);
  views::MdTextButton* jump_to_bottom =
      bubble_->GetJumpToBottomButtonForTesting();
  ASSERT_TRUE(jump_to_bottom);

  AddOverflowingLines("Histogram scroll line");

  base::HistogramTester histogram_tester;
  // Scrolling up and clicking Jump to bottom records `kJumpToBottomClicked`
  // without also recording `kReturnedToBottomByScroll`.
  scroll_view->ScrollToOffset(gfx::PointF(0, 0));
  views::test::RunScheduledLayout(widget_);
  ASSERT_TRUE(jump_to_bottom->GetVisible());
  views::test::ButtonTestApi(jump_to_bottom)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(),
                                  ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON));
  views::test::RunScheduledLayout(widget_);
  histogram_tester.ExpectBucketCount(
      "Accessibility.LiveCaption.ScrollInteraction",
      ScrollInteraction::kScrolledAwayFromBottom, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.LiveCaption.ScrollInteraction",
      ScrollInteraction::kJumpToBottomClicked, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.LiveCaption.ScrollInteraction",
      ScrollInteraction::kReturnedToBottomByScroll, 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.LiveCaption.ScrollInteraction", 2);
}

TEST_F(CaptionBubbleTest, ScrollInteractionHistogramShrinkingPartialText) {
  views::ScrollView* scroll_view = bubble_->GetScrollViewForTesting();
  ASSERT_TRUE(scroll_view);
  views::ScrollBar* scroll_bar = scroll_view->vertical_scroll_bar();
  ASSERT_TRUE(scroll_bar);
  views::MdTextButton* jump_to_bottom =
      bubble_->GetJumpToBottomButtonForTesting();
  ASSERT_TRUE(jump_to_bottom);

  AddOverflowingLines("Histogram scroll line");
  const int max_pos = scroll_bar->GetMaxPosition();
  const int line_height = bubble_->GetLabelForTesting()->GetLineHeight();

  // Shrinking partial text while paused near the bottom clamps the scroll
  // offset to the new bottom while the scrollbar stays visible, and must not
  // emit `kReturnedToBottomByScroll`.
  base::HistogramTester histogram_tester;
  model_->SetPartialText(
      "Temporary partial text wrapping across multiple lines "
      "Temporary partial text wrapping across multiple lines "
      "Temporary partial text wrapping across multiple lines "
      "Temporary partial text wrapping across multiple lines ");
  views::test::RunScheduledLayout(widget_);
  const int max_pos_with_partial = scroll_bar->GetMaxPosition();
  ASSERT_GE(max_pos_with_partial, max_pos + line_height);
  scroll_view->ScrollToOffset(
      gfx::PointF(0, max_pos_with_partial - line_height));
  views::test::RunScheduledLayout(widget_);
  ASSERT_TRUE(jump_to_bottom->GetVisible());
  model_->SetPartialText("");
  views::test::RunScheduledLayout(widget_);
  EXPECT_TRUE(scroll_bar->GetVisible());
  EXPECT_FALSE(jump_to_bottom->GetVisible());
  histogram_tester.ExpectBucketCount(
      "Accessibility.LiveCaption.ScrollInteraction",
      ScrollInteraction::kScrolledAwayFromBottom, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.LiveCaption.ScrollInteraction",
      ScrollInteraction::kReturnedToBottomByScroll, 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.LiveCaption.ScrollInteraction", 1);
}

TEST_F(CaptionBubbleTest, ScrollInteractionHistogramClearText) {
  views::ScrollView* scroll_view = bubble_->GetScrollViewForTesting();
  ASSERT_TRUE(scroll_view);
  views::ScrollBar* scroll_bar = scroll_view->vertical_scroll_bar();
  ASSERT_TRUE(scroll_bar);
  views::MdTextButton* jump_to_bottom =
      bubble_->GetJumpToBottomButtonForTesting();
  ASSERT_TRUE(jump_to_bottom);

  AddOverflowingLines("Histogram scroll line");

  // Clearing text while paused resets scroll state and hides the scrollbar
  // without emitting `kReturnedToBottomByScroll`.
  base::HistogramTester histogram_tester;
  scroll_view->ScrollToOffset(gfx::PointF(0, 0));
  views::test::RunScheduledLayout(widget_);
  ASSERT_TRUE(jump_to_bottom->GetVisible());
  model_->ClearText();
  views::test::RunScheduledLayout(widget_);
  EXPECT_FALSE(scroll_bar->GetVisible());
  EXPECT_FALSE(jump_to_bottom->GetVisible());
  histogram_tester.ExpectBucketCount(
      "Accessibility.LiveCaption.ScrollInteraction",
      ScrollInteraction::kScrolledAwayFromBottom, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.LiveCaption.ScrollInteraction",
      ScrollInteraction::kReturnedToBottomByScroll, 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.LiveCaption.ScrollInteraction", 1);
}

TEST_F(CaptionBubbleTest, TruncatesAtDefault250Lines) {
  EXPECT_EQ(250u, media::kLiveCaptionScrollableMaxLines.Get());
  views::Label* label = bubble_->GetLabelForTesting();
  ASSERT_TRUE(label);

  std::string text;
  for (int i = 0; i < 260; ++i) {
    if (i > 0) {
      text += '\n';
    }
    text += base::StringPrintf("Trunc line %03d", i);
  }
  AddLine(text);
  SyncWidgetSizeAndLayout();

  EXPECT_EQ(label->GetRequiredLines(), 250u);
  EXPECT_EQ(label->GetViewAccessibility().virtual_children().size(), 250u);
  EXPECT_EQ(std::u16string::npos, label->GetText().find(u"Trunc line 009"));
  EXPECT_NE(std::u16string::npos, label->GetText().find(u"Trunc line 010"));
  EXPECT_NE(std::u16string::npos, label->GetText().find(u"Trunc line 259"));
}

TEST_F(CaptionBubbleTest, NonClientHitTest) {
  AddLine("Caption text");
  bubble_->UpdateControlsVisibility(true);
  SyncWidgetSizeAndLayout();

  views::BubbleFrameView* frame_view = bubble_->GetBubbleFrameView();
  ASSERT_TRUE(frame_view);
  EXPECT_EQ(views::BubbleBorder::FLOAT, frame_view->GetArrow());
  EXPECT_EQ(kCornerRadiusDip, bubble_->corner_radius());
  const int expected_corner_radius =
      views::Widget::IsWindowCompositingSupported() ? kCornerRadiusDip : 0;
  EXPECT_EQ(gfx::RoundedCornersF(expected_corner_radius),
            frame_view->GetRoundedCorners());

  gfx::Point label_point =
      bubble_->GetLabelForTesting()->GetBoundsInScreen().CenterPoint();
  views::View::ConvertPointFromScreen(frame_view, &label_point);
  EXPECT_EQ(HTCAPTION, frame_view->NonClientHitTest(label_point));

  gfx::Point close_point =
      bubble_->GetCloseButtonForTesting()->GetBoundsInScreen().CenterPoint();
  views::View::ConvertPointFromScreen(frame_view, &close_point);
  EXPECT_EQ(HTCLIENT, frame_view->NonClientHitTest(close_point));

  EXPECT_EQ(HTNOWHERE, frame_view->NonClientHitTest(gfx::Point(-1, -1)));
}

// Updating caption style after the bubble widget has been destroyed must not
// crash. Regression test for b/595188435.
TEST_F(CaptionBubbleTest, UpdateCaptionStyleAfterBubbleDestroyed) {
  LiveCaptionBubbleSettings settings(&pref_service_);
  CaptionBubbleControllerViews controller(
      &settings, /*application_locale=*/std::string(),
      std::make_unique<TranslationViewWrapper>(&settings));
  views::Widget* caption_widget = controller.GetCaptionWidgetForTesting();
  ASSERT_TRUE(caption_widget);

  caption_widget->CloseNow();
  EXPECT_EQ(nullptr, controller.GetCaptionBubbleForTesting());
  EXPECT_EQ(nullptr, controller.GetCaptionWidgetForTesting());

  ui::CaptionStyle style;
  style.text_size = "150%";
  controller.UpdateCaptionStyle(style);
}

// Non-screen-reader accessibility modes (e.g. kExtendedProperties from desktop
// AT-SPI/UIA clients) must not make CaptionBubbleLabel focusable or add an
// invisible Tab stop between Close and Expand/Collapse or Jump to bottom.
// Regression test for crbug.com/597899672.
TEST_F(CaptionBubbleTest, LabelFocusableOnlyWithActiveScreenReader) {
  views::Label* label = bubble_->GetLabelForTesting();
  views::Button* close_button = bubble_->GetCloseButtonForTesting();
  views::ScrollView* scroll_view = bubble_->GetScrollViewForTesting();
  views::MdTextButton* jump_to_bottom =
      bubble_->GetJumpToBottomButtonForTesting();
  ASSERT_TRUE(label);
  ASSERT_TRUE(close_button);
  ASSERT_TRUE(scroll_view);
  ASSERT_TRUE(jump_to_bottom);

  AddOverflowingLines("Tab traversal line");
  widget_->Activate();
  views::FocusManager* focus_manager = widget_->GetFocusManager();
  ASSERT_TRUE(focus_manager);
#if BUILDFLAG(IS_MAC)
  // Mac buttons are ACCESSIBLE_ONLY. Other platforms keep the production
  // default so FocusSearch uses View::IsFocusable().
  focus_manager->SetKeyboardAccessible(true);
#endif

  EXPECT_FALSE(label->IsFocusable());

  // Enabling kAXModeComplete (which includes kExtendedProperties) without an
  // active screen reader must leave CaptionBubbleLabel unfocusable.
  content::ScopedAccessibilityModeOverride mode_override(ui::kAXModeComplete);
  EXPECT_FALSE(label->IsFocusable());

  // At the bottom (Collapse visible), Tab after Close skips the label and goes
  // directly to the footer button, and Shift+Tab returns directly to Close.
  ASSERT_FALSE(jump_to_bottom->GetVisible());
  close_button->RequestFocus();
  ASSERT_EQ(close_button, focus_manager->GetFocusedView());
  focus_manager->AdvanceFocus(/*reverse=*/false);
  views::View* footer_button = focus_manager->GetFocusedView();
  ASSERT_NE(nullptr, footer_button);
  EXPECT_NE(label, footer_button);
  EXPECT_NE(close_button, footer_button);
  EXPECT_EQ(jump_to_bottom->parent(), footer_button->parent());
  focus_manager->AdvanceFocus(/*reverse=*/true);
  EXPECT_EQ(close_button, focus_manager->GetFocusedView());

  // When scrolled up (Jump to bottom visible), Tab after Close goes directly to
  // Jump to bottom, and Shift+Tab returns directly to Close.
  scroll_view->ScrollToOffset(gfx::PointF(0, 0));
  views::test::RunScheduledLayout(widget_);
  ASSERT_TRUE(jump_to_bottom->GetVisible());
  close_button->RequestFocus();
  ASSERT_EQ(close_button, focus_manager->GetFocusedView());
  focus_manager->AdvanceFocus(/*reverse=*/false);
  EXPECT_EQ(jump_to_bottom, focus_manager->GetFocusedView());
  focus_manager->AdvanceFocus(/*reverse=*/true);
  EXPECT_EQ(close_button, focus_manager->GetFocusedView());

  // Activating a screen reader makes the label focusable on Windows/Linux, and
  // deactivating it restores unfocusable state and moves focus off the label
  // even while kAXModeComplete remains active.
  content::ScopedAccessibilityModeOverride screen_reader_override(
      ui::AXMode::kScreenReader);
#if BUILDFLAG(HAS_NATIVE_ACCESSIBILITY) && !BUILDFLAG(IS_MAC)
  EXPECT_TRUE(label->IsFocusable());
  close_button->RequestFocus();
  focus_manager->AdvanceFocus(/*reverse=*/false);
  EXPECT_EQ(label, focus_manager->GetFocusedView());
  screen_reader_override.ResetMode();
  EXPECT_EQ(jump_to_bottom, focus_manager->GetFocusedView());
#else
  EXPECT_FALSE(label->IsFocusable());
  screen_reader_override.ResetMode();
#endif

  EXPECT_FALSE(label->IsFocusable());
  EXPECT_FALSE(label->HasFocus());
  close_button->RequestFocus();
  focus_manager->AdvanceFocus(/*reverse=*/false);
  EXPECT_EQ(jump_to_bottom, focus_manager->GetFocusedView());
}

TEST_F(CaptionBubbleTest, LabelFocusBehaviorAtConstruction) {
  LiveCaptionBubbleSettings settings(&pref_service_);
  auto new_label_focus_behavior = [&]() {
    CaptionBubbleControllerViews controller(
        &settings, /*application_locale=*/std::string(),
        std::make_unique<TranslationViewWrapper>(&settings));
    return controller.GetCaptionBubbleForTesting()
        ->GetLabelForTesting()
        ->GetFocusBehavior();
  };
  {
    content::ScopedAccessibilityModeOverride complete(ui::kAXModeComplete);
    EXPECT_EQ(views::View::FocusBehavior::NEVER, new_label_focus_behavior());
  }
  {
    content::ScopedAccessibilityModeOverride screen_reader(
        ui::kAXModeComplete | ui::AXMode::kScreenReader);
    EXPECT_EQ(BUILDFLAG(HAS_NATIVE_ACCESSIBILITY) && !BUILDFLAG(IS_MAC)
                  ? views::View::FocusBehavior::ALWAYS
                  : views::View::FocusBehavior::NEVER,
              new_label_focus_behavior());
  }
}

// CaptionBubbleLabel exposes caption text line-by-line via child AXVirtualView
// staticText nodes, so the kDocument label itself must keep an explicitly empty
// accessible name and description across updates and not emit kTextChanged.
// Regression test for crbug.com/598669978.
TEST_F(CaptionBubbleTest, AccessibleNameAndDescriptionStayExplicitlyEmpty) {
  views::Label* label = bubble_->GetLabelForTesting();
  ASSERT_TRUE(label);
  ASSERT_TRUE(label->GetViewAccessibility().IsReadyToNotifyEvents());

  views::test::AXEventCounter counter(views::AXUpdateNotifier::Get());
  auto expect_empty_name_and_description = [&](const char* phase) {
    SCOPED_TRACE(phase);
    EXPECT_TRUE(label->GetViewAccessibility().GetCachedName().empty());
    EXPECT_TRUE(label->GetViewAccessibility().GetCachedDescription().empty());
    ui::AXNodeData node_data;
    label->GetViewAccessibility().GetAccessibleNodeData(&node_data);
    EXPECT_EQ(ax::mojom::Role::kDocument, node_data.role);
    EXPECT_EQ(ax::mojom::NameFrom::kAttributeExplicitlyEmpty,
              node_data.GetNameFrom());
    EXPECT_EQ(ax::mojom::DescriptionFrom::kAttributeExplicitlyEmpty,
              node_data.GetDescriptionFrom());
    EXPECT_EQ(0, counter.GetCount(ax::mojom::Event::kTextChanged, label));
  };

  expect_empty_name_and_description("initial");

  const auto& ax_lines = label->GetViewAccessibility().virtual_children();
  model_->SetPartialText("Hello world");
  expect_empty_name_and_description("partial");
  ASSERT_EQ(1u, ax_lines.size());
  EXPECT_EQ(ax::mojom::Role::kStaticText, ax_lines[0]->GetData().role);
  EXPECT_EQ(u"Hello world", ax_lines[0]->GetCachedName());

  model_->SetPartialText("Hello world again");
  expect_empty_name_and_description("updated partial");
  ASSERT_EQ(1u, ax_lines.size());
  EXPECT_EQ(ax::mojom::Role::kStaticText, ax_lines[0]->GetData().role);
  EXPECT_EQ(u"Hello world again", ax_lines[0]->GetCachedName());

  model_->CommitPartialText();
  expect_empty_name_and_description("committed");
  ASSERT_EQ(1u, ax_lines.size());
  EXPECT_EQ(u"Hello world again", ax_lines[0]->GetCachedName());

  AddOverflowingLines("Overflow line");
  expect_empty_name_and_description("overflowing");
  EXPECT_GT(ax_lines.size(), 1u);
  std::u16string concatenated_lines;
  for (const auto& ax_line : ax_lines) {
    EXPECT_EQ(ax::mojom::Role::kStaticText, ax_line->GetData().role);
    concatenated_lines += ax_line->GetCachedName();
  }
  EXPECT_EQ(label->GetText(), concatenated_lines);

  label->SetCustomTooltipText(u"Overflow tooltip");
  EXPECT_EQ(u"Overflow tooltip", label->GetTooltipText());
  expect_empty_name_and_description("explicit tooltip");
  label->SetCustomTooltipText(std::u16string());
  expect_empty_name_and_description("cleared tooltip");

  label->GetViewAccessibility().SetName(u"Override",
                                        ax::mojom::NameFrom::kAttribute);
  expect_empty_name_and_description("direct SetName");

  {
    content::ScopedAccessibilityModeOverride screen_reader(
        ui::kAXModeComplete | ui::AXMode::kScreenReader);
    views::RunAccessibilityPaintChecks(label);
    expect_empty_name_and_description("screen reader paint checks");
  }

  model_->ClearText();
  expect_empty_name_and_description("cleared");
  EXPECT_TRUE(ax_lines.empty());
}

}  // namespace
}  // namespace captions
